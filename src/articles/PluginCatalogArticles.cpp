// Storyteller-fork additions to PluginCatalogActivity: the way in from
// Home > Articles, and signing in to Readeck on the reader itself.

#include <Logging.h>
#include <Memory.h>

#include <algorithm>

#include "Articles.h"
#include "SilentRestart.h"
#include "activities/ActivityManager.h"
#include "activities/articles/ReadeckSignInActivity.h"
#include "activities/plugins/PluginCatalogActivity.h"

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
