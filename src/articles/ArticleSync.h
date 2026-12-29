#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace freeink {
class SecureHttpClient;
}

// Home > Articles > Sync: what to download and what to remove, by asking
// Readeck. The screens and the downloads are in PluginCatalogActivity.
namespace articles {

struct SyncOptions {
  // Unread articles with one of these tags download by themselves. Kept in the
  // plugin's own setting, so its web page shows the same choice.
  std::vector<std::string> tags;
  // Articles archived in Readeck leave the reader.
  bool removeArchived = false;
  // The owner has been through the options once.
  bool chosen = false;
  // Nothing to do until something is turned on.
  bool empty() const { return tags.empty() && !removeArchived; }
};
SyncOptions loadSyncOptions();
bool saveSyncOptions(const SyncOptions& options);

// Null-safe stop callback and HTTP status in one: what the last request said.
enum class Answer : uint8_t { Ok, SignedOut, NoAnswer };

struct SyncRequests {
  freeink::SecureHttpClient* session = nullptr;
  std::function<bool()> shouldStop;
};

// Readeck's tags in its own order, for the options.
Answer fetchTags(const SyncRequests& requests, std::vector<std::string>& tags);

struct Wanted {
  std::string id, title, site;
};
// Unread articles with the chosen tags that are not on the card. Bounded: a
// first sync of a large tag takes several rounds; `more` tells there is another.
inline constexpr size_t MAX_SYNC_DOWNLOADS = 50;
Answer findDownloads(const SyncRequests& requests, const SyncOptions& options, std::vector<Wanted>& wanted, bool& more);

struct Removed {
  size_t removed = 0;
  size_t highlighted = 0;  // kept: their highlights are only on this reader
  size_t unsent = 0;       // kept: Readeck does not have their reading position yet
};
// Removes the articles Readeck has archived, except those with something
// Readeck has not received.
Answer removeArchived(const SyncRequests& requests, Removed& result);

}  // namespace articles
