// Storyteller-fork additions to PluginCatalogActivity: the way in from
// Home > Articles, and signing in to Readeck on the reader itself.

#include <Logging.h>
#include <Memory.h>
#include <SecureHttpClient.h>

#include <algorithm>

#include "Articles.h"
#include "CrossPointState.h"
#include "SilentRestart.h"
#include "activities/ActivityManager.h"
#include "activities/articles/ReadeckSignInActivity.h"
#include "activities/articles/ReadeckSyncOptionsActivity.h"
#include "activities/plugins/PluginCatalogActivity.h"
#include "components/CatalogScreens.h"
#include "util/PluginEvents.h"
#include "util/StringUtils.h"

PluginCatalogActivity::PluginCatalogActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                             const articles::Visit visit)
    : CatalogActivity("PluginCatalog", renderer, mappedInput), fromHome(true), forArticles(true), visit(visit) {}

bool PluginCatalogActivity::isReadeck() const { return !manifestPath.empty() && pickerReturnName == articles::PLUGIN; }

// Same as choosing Readeck in the plugin list. Without the plugin, the list
// stays, with Plugin Hub on it.
void PluginCatalogActivity::openReadeckCatalog() {
  const auto plugin = std::find_if(installedPlugins.begin(), installedPlugins.end(),
                                   [](const PluginRef& ref) { return ref.name == articles::PLUGIN; });
  if (plugin == installedPlugins.end() || plugin->deviceKind != PluginLocations::DeviceKind::Catalog) return;
  pickerReturnName = plugin->name;
  manifestPath = plugin->manifestPath;
  catalogTitle = plugin->title;
  enterCatalog();
}

void PluginCatalogActivity::leaveToArticles() {
  returnToArticlesOnNextRestart();
  activityManager.goToArticles();
}

// The plugin only knows how to sign in from its web page. For Readeck, the
// reader can do it, once per visit: a token refused right after signing in
// needs a look at the server, not another round.
void PluginCatalogActivity::showNotSignedIn() {
  if (isReadeck() && !readeckSignInDone) {
    if (auto signIn = makeUniqueNoThrow<ReadeckSignInActivity>(renderer, mappedInput)) {
      startActivityForResult(std::move(signIn), [this](const ActivityResult& result) {
        RenderLock lock(*this);
        if (result.isCancelled) {
          exitCatalog();
          return;
        }
        readeckSignInDone = true;
        readeckArchivesTried = false;
        manifest.listIndexLoaded = false;
        startBrowse();
      });
      return;
    }
    LOG_ERR("PCAT", "OOM: Readeck sign-in");
  }
  state = State::NO_TOKEN;
  requestUpdate();
}

// Backing out of the network list is a choice, not a failure to report.
void PluginCatalogActivity::wifiSelectionCancelled() {
  if (forArticles)
    leaveToArticles();
  else
    CatalogActivity::wifiSelectionCancelled();
}

std::function<bool()> PluginCatalogActivity::readeckStop() {
  if (!isReadeck()) return nullptr;
  readeckWait.emplace(mappedInput, renderer);
  return [this] { return readeckWait->check(); };
}

bool PluginCatalogActivity::sendReadeckArchives() {
  if (readeckArchivesTried) return true;
  readeckArchivesTried = true;
  articles::sendArchives(SIZE_MAX, readeckStop());
  if (!readeckWait->finish()) return true;
  exitCatalog();
  return false;
}

void PluginCatalogActivity::failBrowse() {
  if (!isReadeck()) {
    fail(StrId::STR_FETCH_FEED_FAILED);
    return;
  }
  readeckArchivesTried = false;  // Retry sends them again
  if (!readeckWait || !readeckWait->finish()) {
    fail(StrId::STR_READECK_OFFLINE);
  } else if (currentList >= 0 && manifest.browseLists.size() > 1) {
    readeckArchivesTried = true;
    currentList = -1;  // back to the lists, which are there already
    startBrowse();
  } else {
    exitCatalog();
  }
}

// Where this article would be saved, when that very article is there already.
std::string PluginCatalogActivity::articleOnReader(const Item& item) const {
  std::string path = articles::placeFor(
      downloadDir() + '/' + StringUtils::sanitizeFilename(substituted(manifest.filenameTpl, &item)), item.id);
  if (!articles::isOnReader(path, item.id)) path.clear();
  return path;
}

void PluginCatalogActivity::markArticlesOnReader() {
  for (size_t i = 0; i < itemCount; ++i) items[i].status = articleOnReader(items[i]).empty() ? "" : tr(STR_DOWNLOADED);
}

// Leaves the network boot straight into the reader, as a Storyteller book does.
void PluginCatalogActivity::openArticle(const std::string& path) {
#ifdef SIMULATOR
  activityManager.goToReader(path, true);
#else
  APP_STATE.openEpubPath = path;
  if (!APP_STATE.saveToFile() || !silentRestartToReader()) {
    LOG_ERR("PCAT", "Cannot reopen into %s", path.c_str());
    leaveToArticles();
  }
#endif
}

// --- Sync ---
// Runs without the render lock, as a download does: each step takes it to
// change what is on the screen.

void PluginCatalogActivity::showSyncStep(const StrId message) {
  {
    RenderLock lock(*this);
    state = State::LOADING;
    statusMessage = I18N.get(message);
  }
  requestUpdateAndWait();
}

bool PluginCatalogActivity::syncEnded(const articles::Answer answer) {
  RenderLock lock(*this);
  if (readeckWait && readeckWait->finish()) {
    exitCatalog();
  } else if (answer == articles::Answer::SignedOut) {
    showNotSignedIn();
  } else if (answer == articles::Answer::NoAnswer) {
    fail(StrId::STR_READECK_OFFLINE);
  } else {
    return false;
  }
  return true;
}

void PluginCatalogActivity::chooseSyncOptions() {
  showSyncStep(StrId::STR_LOADING);
  std::vector<std::string> tags;
  const auto answer = articles::fetchTags({session.get(), readeckStop()}, tags);
  if (syncEnded(answer)) return;
  RenderLock lock(*this);
  auto options = makeUniqueNoThrow<ReadeckSyncOptionsActivity>(renderer, mappedInput, std::move(tags),
                                                               StrId::STR_ARTICLES_SYNC_NOW);
  if (!options) {
    LOG_ERR("PCAT", "OOM: sync options");
    fail(StrId::STR_MEMORY_ERROR);
    return;
  }
  startActivityForResult(std::move(options), [this](const ActivityResult& result) {
    RenderLock resultLock(*this);
    if (result.isCancelled) {
      exitCatalog();
      return;
    }
    syncOptionsDone = true;
    startBrowse();
  });
}

bool PluginCatalogActivity::offerSyncOptions() {
  if (!readeckSignInDone || syncOptionsDone || articles::loadSyncOptions().chosen) return true;
  syncOptionsDone = true;  // once, also when Readeck does not answer
  std::vector<std::string> tags;
  if (articles::fetchTags({session.get(), readeckStop()}, tags) != articles::Answer::Ok) {
    if (!readeckWait->finish()) return true;
    exitCatalog();
    return false;
  }
  auto options =
      makeUniqueNoThrow<ReadeckSyncOptionsActivity>(renderer, mappedInput, std::move(tags), StrId::STR_CONTINUE);
  if (!options) {
    LOG_ERR("PCAT", "OOM: sync options");
    return true;
  }
  startActivityForResult(std::move(options), [this](const ActivityResult&) {
    RenderLock lock(*this);
    startBrowse();
  });
  return false;
}

void PluginCatalogActivity::syncReadeckNow() {
  {
    RenderLock lock(*this);
    syncSummary.clear();
    syncedAll = true;
    downloadedArticle.clear();
    loadConfig();
    if (!loadToken()) {
      showNotSignedIn();
      return;
    }
  }
  const auto options = articles::loadSyncOptions();
  if (!syncOptionsDone && (visit == articles::Visit::SyncOptions || !options.chosen || options.empty())) {
    chooseSyncOptions();
    return;
  }

  // Looking first: it tells whether Readeck answers, and Back can end it.
  showSyncStep(StrId::STR_ARTICLES_SYNC_LOOKING);
  const articles::SyncRequests requests{session.get(), readeckStop()};
  std::vector<articles::Wanted> wanted;
  bool more = false;
  if (syncEnded(articles::findDownloads(requests, options, wanted, more))) return;
  // Oldest first, so that the newest article ends up on top of the list.
  std::reverse(wanted.begin(), wanted.end());

  showSyncStep(StrId::STR_ARTICLES_SYNC_SENDING);
  constexpr size_t MAX_EVENTS = 8;  // positions left by articles closed without Wi-Fi
  pluginevents::drain(nullptr, MAX_EVENTS);
  const size_t before = articles::pendingArchives();
  articles::sendArchives(SIZE_MAX, requests.shouldStop);
  const size_t waiting = articles::pendingArchives();
  articles::Removed removed;
  const auto answer = options.removeArchived ? articles::removeArchived(requests, removed) : articles::Answer::Ok;
  if (syncEnded(answer)) return;

  const auto say = [this](const StrId format, const size_t count) {
    if (count == 0) return;
    char line[160];
    snprintf(line, sizeof(line), I18N.get(format), static_cast<unsigned>(count));
    syncSummary.emplace_back(line);
  };
  std::string failure;
  const size_t downloaded = downloadTagged(wanted, failure);
  if (downloaded > wanted.size()) return;  // ended: another screen is up
  RenderLock lock(*this);
  downloadHeading.clear();
  if (downloaded != 1) downloadedArticle.clear();  // else the summary offers to open it
  syncedAll = downloaded == wanted.size() && waiting == 0;
  say(StrId::STR_ARTICLES_SYNC_DOWNLOADED_FORMAT, downloaded);
  say(StrId::STR_ARTICLES_SYNC_SENT_FORMAT, before - std::min(before, waiting));
  say(StrId::STR_ARTICLES_SYNC_REMOVED_FORMAT, removed.removed);
  say(StrId::STR_ARTICLES_SYNC_KEPT_FORMAT, removed.highlighted);
  say(StrId::STR_ARTICLES_SYNC_UNSENT_FORMAT, removed.unsent);
  say(StrId::STR_ARTICLES_SYNC_WAITING_FORMAT, waiting);
  say(StrId::STR_ARTICLES_SYNC_FAILED_FORMAT, wanted.size() - downloaded);
  if (!failure.empty()) syncSummary.push_back(std::move(failure));
  if (more) syncSummary.emplace_back(tr(STR_ARTICLES_SYNC_MORE));
  if (options.empty()) syncSummary.emplace_back(tr(STR_ARTICLES_SYNC_NO_TAG_ON));
  if (syncSummary.empty()) syncSummary.emplace_back(tr(STR_ARTICLES_SYNC_NOTHING));
  state = State::DONE;
  requestUpdate();
}

size_t PluginCatalogActivity::downloadTagged(const std::vector<articles::Wanted>& wanted, std::string& failure) {
  constexpr size_t ENDED = SIZE_MAX;
  size_t downloaded = 0, failedInARow = 0;
  for (size_t i = 0; i < wanted.size(); ++i) {
    Item item;
    item.id = wanted[i].id;
    item.title = wanted[i].title;
    item.author = wanted[i].site;
    {
      RenderLock lock(*this);
      beginDownload(item.title);
      char heading[64];
      snprintf(heading, sizeof(heading), tr(STR_ARTICLES_SYNC_PROGRESS_FORMAT), static_cast<unsigned>(i + 1),
               static_cast<unsigned>(wanted.size()));
      downloadHeading = heading;
    }
    requestUpdateAndWait();
    const auto result = downloadBook(item);
    if (result == HttpDownloader::OK) {
      ++downloaded;
      failedInARow = 0;
      continue;
    }
    if (result == HttpDownloader::ABORTED) {
      RenderLock lock(*this);
      finishDownload(result);  // to Articles, or Home
      return ENDED;
    }
    if (result == HttpDownloader::UNAUTHORIZED) {
      readeckWait.reset();
      syncEnded(articles::Answer::SignedOut);
      return ENDED;
    }
    if (failure.empty()) failure = item.title + ": " + (failureText.empty() ? tr(STR_DOWNLOAD_FAILED) : failureText);
    // One bad article does not stop the rest; a full card or a dead line does.
    if (++failedInARow == 2 || result == HttpDownloader::INSUFFICIENT_SPACE) break;
  }
  return downloaded;
}

void PluginCatalogActivity::buildSyncSummary(UiScreen& screen) {
  std::vector<CatalogLine> lines;
  lines.reserve(syncSummary.size() + 1);
  lines.push_back({syncedAll ? tr(STR_ARTICLES_SYNC_DONE) : tr(STR_ARTICLES_SYNC_NOT_ALL), true});
  for (const auto& line : syncSummary) lines.push_back({line.c_str()});
  catalogCenteredBlock(screen, lines.data(), lines.size());
}
