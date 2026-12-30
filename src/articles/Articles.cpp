#include "Articles.h"

#include <ArduinoJson.h>
#include <FilePublication.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <utility>

#include "RecentBooksStore.h"
#include "activities/ActivityManager.h"
#include "activities/home/BookActions.h"
#include "util/PluginHttp.h"
#include "util/PluginLocations.h"

extern ActivityManager activityManager;

namespace articles {
namespace {

constexpr char QUEUE_FILE[] = "/.crosspoint/article-archive.txt";
constexpr size_t MAX_QUEUE_BYTES = 16 * 1024;
constexpr size_t NAME_BUFFER_SIZE = 500;
constexpr size_t MAX_ID_BYTES = 64;
constexpr size_t MAX_ARCHIVE_RESPONSE = 8 * 1024;

struct Pending {
  std::string id;
  std::string path;
};

std::string sidecarOf(const std::string& path) { return path + ".meta.json"; }

// Bookmark ids go into a URL and a line of the queue file.
bool validId(const std::string& id) {
  return !id.empty() && id.size() <= MAX_ID_BYTES && std::all_of(id.begin(), id.end(), [](const unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '_';
  });
}

std::vector<Pending> loadQueue() {
  std::vector<Pending> queue;
  if (!FilePublication::recover() || !Storage.exists(QUEUE_FILE)) return queue;
  std::string raw;
  if (!Storage.readFileToString("ART", QUEUE_FILE, MAX_QUEUE_BYTES, raw)) {
    LOG_ERR("ART", "Cannot read the archive queue");
    return queue;
  }
  queue.reserve(static_cast<size_t>(std::count(raw.begin(), raw.end(), '\n')));
  for (size_t start = 0; start < raw.size();) {
    size_t end = raw.find('\n', start);
    if (end == std::string::npos) end = raw.size();
    const size_t tab = raw.find('\t', start);
    if (tab != std::string::npos && tab < end) {
      Pending entry{raw.substr(start, tab - start), raw.substr(tab + 1, end - tab - 1)};
      // The file is on a card anyone can edit, and its paths get deleted.
      if (validId(entry.id) && isArticlePath(entry.path) && entry.path.find("..") == std::string::npos)
        queue.push_back(std::move(entry));
    }
    start = end + 1;
  }
  return queue;
}

bool saveQueue(const std::vector<Pending>& queue) {
  if (queue.empty()) return !Storage.exists(QUEUE_FILE) || Storage.remove(QUEUE_FILE);
  std::string staged;
  HalFile file;
  if (!FilePublication::recover() || !FilePublication::stagePath(QUEUE_FILE, "articles", staged) ||
      !Storage.openFileForWrite("ART", staged, file))
    return false;
  bool written = true;
  for (const auto& entry : queue) {
    const std::string line = entry.id + '\t' + entry.path + '\n';
    written = written && file.write(line.data(), line.size()) == line.size();
  }
  written = written && file.sync();
  const bool closed = file.close();
  if (written && closed && FilePublication::publish(staged.c_str(), QUEUE_FILE)) return true;
  LOG_ERR("ART", "Cannot save the archive queue");
  return false;
}

// Readeck's own "no such bookmark". Any other web server answers 404 too, and
// that must not delete an article.
bool saysNotFound(const String& response) {
  JsonDocument answer;
  return deserializeJson(answer, response) == DeserializationError::Ok && answer["status"] == 404;
}

}  // namespace

std::string bookmarkId(const std::string& path) {
  if (!isArticlePath(path)) return {};
  pluginhttp::Headers sidecar;
  pluginhttp::loadConfigFile(sidecarOf(path), sidecar);
  for (auto& field : sidecar)
    if (field.first == "readeck_id" && validId(field.second)) return std::move(field.second);
  return {};
}

bool removeFromCard(const std::string& path) {
  if (Storage.exists(path.c_str()) && !BookActions::deleteFile(path)) return false;
  RECENT_BOOKS.removeByPath(path);
  const std::string sidecar = sidecarOf(path);
  return !Storage.exists(sidecar.c_str()) || Storage.remove(sidecar.c_str());
}

bool loadAccount(Account& account) {
  const std::string dir = PluginLocations::findPluginDir(PLUGIN);
  if (dir.empty()) return false;
  pluginhttp::Headers config;
  pluginhttp::loadConfigFile(dir + "/config.json", config);
  const auto server =
      std::find_if(config.begin(), config.end(), [](const auto& entry) { return entry.first == "server"; });
  if (server == config.end() || server->second.empty()) return false;
  account.server = server->second;
  return pluginhttp::loadTokenFromFile(dir + "/token.json", "access_token", account.token);
}

std::string titleOf(const std::string& path) {
  const size_t slash = path.find_last_of('/');
  const size_t start = slash == std::string::npos ? 0 : slash + 1;
  const size_t dot = path.rfind('.');
  return path.substr(start, dot == std::string::npos || dot <= start ? std::string::npos : dot - start);
}

std::string pathOf(const Entry& entry) { return std::string(FOLDER) + '/' + entry.name; }

bool available() { return Storage.exists(FOLDER) || !PluginLocations::findPluginDir(PLUGIN).empty(); }

std::vector<Entry> list() {
  std::vector<Entry> found;
  if (!Storage.exists(FOLDER)) return found;
  HalFile folder = Storage.open(FOLDER);
  if (!folder || !folder.isDirectory()) {
    LOG_ERR("ART", "Cannot open %s", FOLDER);
    return found;
  }
  const auto name = makeUniqueNoThrow<char[]>(NAME_BUFFER_SIZE);
  if (!name) {
    LOG_ERR("ART", "OOM: article names");
    folder.close();
    return found;
  }
  const auto queue = loadQueue();
  found.reserve(16);
  folder.rewindDirectory();
  for (HalFile file = folder.openNextFile(); file; file = folder.openNextFile()) {
    const bool regular = !file.isDirectory() && file.getName(name.get(), NAME_BUFFER_SIZE) > 0 && name[0] != '.';
    uint32_t added = regular ? file.creationTime() : 0;
    if (regular && added == 0) added = file.modificationTime();  // some computers write no creation date
    file.close();
    if (!regular) continue;
    Entry entry{name.get(), added};
    const std::string path = pathOf(entry);
    if (!isArticlePath(path)) continue;
    if (std::any_of(queue.begin(), queue.end(), [&path](const Pending& waiting) { return waiting.path == path; }))
      continue;
    // A card copied without dates keeps folder order, last file first: the
    // card adds new files at the end.
    const auto place = std::upper_bound(found.begin(), found.end(), entry,
                                        [](const Entry& a, const Entry& b) { return a.added >= b.added; });
    if (found.size() == MAX_LISTED && place == found.end()) continue;
    found.insert(place, std::move(entry));
    if (found.size() > MAX_LISTED) found.pop_back();
  }
  folder.close();
  return found;
}

std::vector<std::string> namesAfter(const std::string& path, const size_t maxCount) {
  auto entries = list();
  const auto current =
      std::find_if(entries.begin(), entries.end(), [&path](const Entry& entry) { return pathOf(entry) == path; });
  std::vector<std::string> names;
  if (current == entries.end()) return names;
  names.reserve(maxCount);
  for (auto entry = current + 1; entry != entries.end() && names.size() < maxCount; ++entry)
    names.push_back(std::move(entry->name));
  return names;
}

Setup setup() {
  if (PluginLocations::findPluginDir(PLUGIN).empty()) return Setup::NoPlugin;
  Account account;
  return loadAccount(account) ? Setup::Ready : Setup::NotSignedIn;
}

bool hasBookmark(const std::string& path) { return !bookmarkId(path).empty(); }

bool waitsToBeArchived(const std::string& path) {
  const auto queue = loadQueue();
  return std::any_of(queue.begin(), queue.end(), [&path](const Pending& entry) { return entry.path == path; });
}

bool isOnReader(const std::string& path, const std::string& bookmark) {
  return !bookmark.empty() && bookmarkId(path) == bookmark && Storage.exists(path.c_str()) && !waitsToBeArchived(path);
}

std::string placeFor(std::string path, const std::string& bookmark) {
  constexpr size_t ID_CHARS = 6;
  constexpr size_t MAX_NAME = 200;  // room for the id and the sidecar's ending
  const size_t dot = path.rfind('.');
  if (!validId(bookmark) || dot == std::string::npos) return path;
  const size_t name = path.rfind('/') + 1;
  std::string other = path.substr(0, dot);
  if (other.size() - name > MAX_NAME) {
    size_t end = name + MAX_NAME;
    while (end > name && (static_cast<unsigned char>(other[end]) & 0xC0) == 0x80) --end;  // not inside a character
    other.resize(end);
  }
  other += " (" + bookmark.substr(bookmark.size() - std::min(ID_CHARS, bookmark.size())) + ")" + path.substr(dot);
  if (Storage.exists(other.c_str()) && bookmarkId(other) == bookmark) return other;
  if (!Storage.exists(path.c_str())) return path;
  const std::string there = bookmarkId(path);
  return there.empty() || there == bookmark ? path : other;
}

ArchiveResult archive(const std::string& path) {
  std::string id = bookmarkId(path);
  if (id.empty()) return ArchiveResult::NotFromReadeck;

  auto queue = loadQueue();
  if (std::any_of(queue.begin(), queue.end(), [&path](const Pending& entry) { return entry.path == path; }))
    return ArchiveResult::Queued;
  size_t bytes = id.size() + path.size() + 2;
  for (const auto& entry : queue) bytes += entry.id.size() + entry.path.size() + 2;
  if (bytes > MAX_QUEUE_BYTES) return ArchiveResult::QueueFull;
  queue.push_back({std::move(id), path});
  if (!saveQueue(queue)) return ArchiveResult::SaveFailed;
  LOG_INF("ART", "Archive queued: %s", path.c_str());
  return ArchiveResult::Queued;
}

void cancelArchive(const std::string& path) {
  auto queue = loadQueue();
  const auto end =
      std::remove_if(queue.begin(), queue.end(), [&path](const Pending& entry) { return entry.path == path; });
  if (end == queue.end()) return;
  queue.erase(end, queue.end());
  saveQueue(queue);
}

size_t pendingArchives() { return loadQueue().size(); }

void sendArchives(const size_t maxRequests, const std::function<bool()>& shouldStop, const uint32_t timeoutMs) {
  auto queue = loadQueue();
  Account account;
  if (queue.empty() || !loadAccount(account)) return;
  const std::string openPath = activityManager.getCurrentBookPath();
  const pluginhttp::Headers headers = {{"Authorization", "Bearer " + account.token},
                                       {"Content-Type", "application/json"}};
  size_t requests = 0;
  bool changed = false;
  for (auto entry = queue.begin(); entry != queue.end() && requests < maxRequests && !(shouldStop && shouldStop());) {
    if (entry->path == openPath) {  // reopened from File Browser: wait until it is closed
      ++entry;
      continue;
    }
    ++requests;
    String response;
    const int status =
        pluginhttp::request(nullptr, account.server + "/api/bookmarks/" + entry->id, "PATCH", R"({"is_archived":true})",
                            headers, response, MAX_ARCHIVE_RESPONSE, nullptr, shouldStop, timeoutMs);
    // Deleted in Readeck meanwhile: there is nothing left to keep it for.
    const bool gone = status == 404 && saysNotFound(response);
    if (!gone && (status < 200 || status >= 300)) {
      LOG_ERR("ART", "Archive not accepted (%d); trying again at the next connection", status);
      break;
    }
    if (!removeFromCard(entry->path)) {
      LOG_ERR("ART", "Archived, but cannot remove %s yet", entry->path.c_str());
      ++entry;
      continue;
    }
    LOG_INF("ART", "Archived in Readeck and removed: %s", entry->path.c_str());
    entry = queue.erase(entry);
    changed = true;
  }
  if (changed) saveQueue(queue);
}

}  // namespace articles
