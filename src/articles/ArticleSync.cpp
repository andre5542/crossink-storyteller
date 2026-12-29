#include "ArticleSync.h"

#include <ArduinoJson.h>
#include <FilePublication.h>
#include <HalStorage.h>
#include <JsonListParser.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <string_view>
#include <utility>

#include "Articles.h"
#include "ClippingStore.h"
#include "ReadeckAccount.h"
#include "activities/Activity.h"
#include "activities/ActivityManager.h"
#include "util/PluginEvents.h"
#include "util/PluginHttp.h"
#include "util/PluginLocations.h"

extern ActivityManager activityManager;

namespace articles {
namespace {

constexpr char OPTIONS_FILE[] = "/.crosspoint/article-sync.json";
constexpr size_t MAX_OPTIONS_BYTES = 512;
// Lists of bookmarks carry every article's summary, so they go through the card.
constexpr char LIST_FILE[] = "/.crosspoint/article-sync-list.json";
constexpr size_t MAX_LIST_BYTES = 1024 * 1024;
constexpr size_t PAGE_SIZE = 20;
constexpr size_t IDS_PER_REQUEST = 16;
constexpr size_t MAX_TAGS = 60;
constexpr size_t NAME_BUFFER_SIZE = 500;
constexpr uint32_t TIMEOUT_MS = 20000;

// Tags are kept comma-separated and quoted in Readeck's filter.
bool usableTag(const std::string& tag) {
  return !tag.empty() && tag.size() <= 64 && tag.find_first_of(",\"{}") == std::string::npos;
}

std::vector<std::string> splitTags(const std::string_view text) {
  std::vector<std::string> tags;
  for (size_t start = 0; start <= text.size();) {
    size_t end = text.find(',', start);
    if (end == std::string_view::npos) end = text.size();
    std::string tag(text.substr(start, end - start));
    tag.erase(0, std::min(tag.find_first_not_of(' '), tag.size()));
    while (!tag.empty() && tag.back() == ' ') tag.pop_back();
    if (usableTag(tag) && std::find(tags.begin(), tags.end(), tag) == tags.end()) tags.push_back(std::move(tag));
    start = end + 1;
  }
  return tags;
}

std::string pluginSetting(const char* key) {
  const std::string dir = PluginLocations::findPluginDir(PLUGIN);
  pluginhttp::Headers config;
  if (!dir.empty()) pluginhttp::loadConfigFile(dir + "/config.json", config);
  for (auto& entry : config)
    if (entry.first == key) return std::move(entry.second);
  return {};
}

using RowSink = std::function<void(JsonListParser::Row&)>;

// Fetches one list and hands its rows to `sink`.
Answer fetchList(const SyncRequests& requests, const Account& account, const std::string& path,
                 const std::string& titleField, const RowSink& sink) {
  const pluginhttp::Headers headers = {{"Authorization", "Bearer " + account.token}, {"Accept", "application/json"}};
  const int status = pluginhttp::requestToFile(requests.session, account.server + path, "GET", "", headers, LIST_FILE,
                                               MAX_LIST_BYTES, requests.shouldStop, TIMEOUT_MS);
  Answer answer = status == 401 || status == 403 ? Answer::SignedOut : Answer::NoAnswer;
  if (status == 200) {
    static const std::string ID = "id", SITE = "site_name", NONE;
    const std::string* const fields[JsonListParser::F_COUNT] = {&titleField, &SITE, &ID, &NONE, &NONE, &NONE};
    auto parser = makeUniqueNoThrow<JsonListParser>(
        NONE, fields, NONE,
        [](void* context, JsonListParser::Row& row) { (*static_cast<const RowSink*>(context))(row); },
        const_cast<RowSink*>(&sink));
    HalFile file;
    if (parser && Storage.openFileForRead("ART", LIST_FILE, file)) {
      const bool parsed = parser->parse(
          [](void* f, char* buffer, size_t length) { return static_cast<HalFile*>(f)->read(buffer, length); }, &file);
      if (file.close() && parsed) answer = Answer::Ok;
    }
  }
  if (answer != Answer::Ok) LOG_ERR("ART", "Readeck list failed (HTTP %d)", status);
  Storage.remove(LIST_FILE);
  return answer;
}

struct OnCard {
  std::string id, path;
};

// Every article with a bookmark, also those the list leaves out.
std::vector<OnCard> articlesOnCard() {
  std::vector<OnCard> found;
  if (!Storage.exists(FOLDER)) return found;
  std::vector<std::string> names;
  {
    HalFile folder = Storage.open(FOLDER);
    const auto name = makeUniqueNoThrow<char[]>(NAME_BUFFER_SIZE);
    if (!folder || !folder.isDirectory() || !name) return found;
    folder.rewindDirectory();
    for (HalFile file = folder.openNextFile(); file; file = folder.openNextFile()) {
      if (!file.isDirectory() && file.getName(name.get(), NAME_BUFFER_SIZE) > 0 && name[0] != '.')
        names.emplace_back(name.get());
      file.close();
    }
    folder.close();
  }
  found.reserve(names.size() / 2 + 1);
  for (const auto& name : names) {
    std::string path = std::string(FOLDER) + '/' + name;
    std::string id = bookmarkId(path);
    if (!id.empty()) found.push_back({std::move(id), std::move(path)});
  }
  return found;
}

}  // namespace

SyncOptions loadSyncOptions() {
  SyncOptions options;
  options.tags = splitTags(pluginSetting("auto_labels"));
  std::string raw;
  JsonDocument saved;
  if (FilePublication::recover() && Storage.exists(OPTIONS_FILE) &&
      Storage.readFileToString("ART", OPTIONS_FILE, MAX_OPTIONS_BYTES, raw) &&
      deserializeJson(saved, raw) == DeserializationError::Ok) {
    options.chosen = true;
    options.removeArchived = saved["remove_archived"] | false;
  }
  return options;
}

bool saveSyncOptions(const SyncOptions& options) {
  std::string tags;
  for (const auto& tag : options.tags) {
    if (!tags.empty()) tags += ", ";
    tags += tag;
  }
  if (tags != pluginSetting("auto_labels") && !readeck::saveAutoLabels(tags)) return false;

  JsonDocument saved;
  saved["remove_archived"] = options.removeArchived;
  std::string text, staged;
  serializeJson(saved, text);
  HalFile file;
  if (!FilePublication::recover() || !FilePublication::stagePath(OPTIONS_FILE, "article-sync", staged) ||
      !Storage.openFileForWrite("ART", staged, file))
    return false;
  const bool written = file.write(text.data(), text.size()) == text.size() && file.sync();
  const bool closed = file.close();
  return written && closed && FilePublication::publish(staged.c_str(), OPTIONS_FILE);
}

Answer fetchTags(const SyncRequests& requests, std::vector<std::string>& tags) {
  tags.clear();
  Account account;
  if (!loadAccount(account)) return Answer::SignedOut;
  return fetchList(requests, account, "/api/bookmarks/labels", "name", [&tags](JsonListParser::Row& row) {
    if (tags.size() < MAX_TAGS && usableTag(row.field[JsonListParser::F_TITLE]))
      tags.push_back(std::move(row.field[JsonListParser::F_TITLE]));
  });
}

Answer findDownloads(const SyncRequests& requests, const SyncOptions& options, std::vector<Wanted>& wanted,
                     bool& more) {
  wanted.clear();
  more = false;
  Account account;
  if (!loadAccount(account)) return Answer::SignedOut;
  if (options.tags.empty())  // nothing to look for, but does Readeck answer?
    return fetchList(requests, account, "/api/bookmarks?limit=1", "title", [](JsonListParser::Row&) {});
  const auto onCard = articlesOnCard();
  // Tags the plugin's page says to leave out, ready for the address.
  const std::string leaveOut = pluginSetting("exclude_labels");
  for (const auto& tag : options.tags) {
    const std::string query = "/api/bookmarks?type=article&is_archived=false&is_loaded=true&labels=" +
                              pluginhttp::urlEncodeQuery("\"" + tag + "\"") + "%20" + leaveOut +
                              "&limit=" + std::to_string(PAGE_SIZE) + "&offset=";
    for (size_t offset = 0, rows = PAGE_SIZE; rows == PAGE_SIZE; offset += PAGE_SIZE) {
      rows = 0;
      const Answer answer =
          fetchList(requests, account, query + std::to_string(offset), "title", [&](JsonListParser::Row& row) {
            ++rows;
            std::string& id = row.field[JsonListParser::F_ID];
            const auto same = [&id](const auto& other) { return other.id == id; };
            if (id.empty() || row.field[JsonListParser::F_TITLE].empty() ||
                std::any_of(onCard.begin(), onCard.end(), same) || std::any_of(wanted.begin(), wanted.end(), same))
              return;
            if (wanted.size() >= MAX_SYNC_DOWNLOADS) {
              more = true;
              return;
            }
            wanted.push_back({std::move(id), std::move(row.field[JsonListParser::F_TITLE]),
                              std::move(row.field[JsonListParser::F_AUTHOR])});
          });
      if (answer != Answer::Ok) return answer;
      if (more) return Answer::Ok;
    }
  }
  return Answer::Ok;
}

Answer removeArchived(const SyncRequests& requests, Removed& result) {
  result = {};
  Account account;
  if (!loadAccount(account)) return Answer::SignedOut;
  const auto onCard = articlesOnCard();
  const std::string openPath = activityManager.getCurrentBookPath();
  for (size_t start = 0; start < onCard.size(); start += IDS_PER_REQUEST) {
    const size_t end = std::min(start + IDS_PER_REQUEST, onCard.size());
    std::string query = "/api/bookmarks?is_archived=true&limit=" + std::to_string(IDS_PER_REQUEST);
    for (size_t i = start; i < end; ++i) query += "&id=" + onCard[i].id;
    std::vector<std::string> archived;
    const Answer answer = fetchList(requests, account, query, "title", [&archived](JsonListParser::Row& row) {
      archived.push_back(std::move(row.field[JsonListParser::F_ID]));
    });
    if (answer != Answer::Ok) return answer;
    for (size_t i = start; i < end; ++i) {
      const auto& [id, path] = onCard[i];
      if (std::find(archived.begin(), archived.end(), id) == archived.end() || path == openPath) continue;
      if (waitsToBeArchived(path) || pluginevents::hasQueuedFor(path)) {
        ++result.unsent;
      } else if (ClippingStore::hasStoredStateForFilePath(path, "epub")) {
        ++result.highlighted;
      } else if (removeFromCard(path)) {
        LOG_INF("ART", "Archived in Readeck, removed here: %s", path.c_str());
        ++result.removed;
      }
    }
  }
  return Answer::Ok;
}

}  // namespace articles
