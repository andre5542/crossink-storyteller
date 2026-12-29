// Storyteller-fork additions to PluginCatalogActivity: the way in from
// Home > Articles, and signing in to Readeck on the reader itself.

#include <Logging.h>
#include <Memory.h>

#include <algorithm>

#include "Articles.h"
#include "CrossPointState.h"
#include "SilentRestart.h"
#include "activities/ActivityManager.h"
#include "activities/articles/ReadeckSignInActivity.h"
#include "activities/plugins/PluginCatalogActivity.h"
#include "util/StringUtils.h"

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
  std::string path = downloadDir() + '/' + StringUtils::sanitizeFilename(substituted(manifest.filenameTpl, &item));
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
