#pragma once

#include <LibraryScanPolicy.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

// Articles saved in Readeck and downloaded by its SD plugin. They sit in their
// own folder with a "<file>.meta.json" sidecar naming the Readeck bookmark, and
// have their own screen instead of a place among the books: the Library skips
// the folder, and opening one leaves Home's recent books alone.
namespace articles {

inline constexpr char PLUGIN[] = "readeck";
inline constexpr char FOLDER[] = "/Readeck";
inline constexpr std::string_view FOLDER_NAME = "readeck";  // folded, as FAT compares names

// An EPUB inside the articles folder. Reads nothing from the card.
inline bool isArticlePath(std::string_view path) {
  path = library::normalizeLibraryRootAliases(path);
  const size_t slash = path.find('/');
  if (slash == std::string_view::npos || !library::matchesFoldedLibraryName(path.substr(0, slash), FOLDER_NAME))
    return false;
  constexpr std::string_view EXTENSION = ".epub";
  return path.size() - slash > EXTENSION.size() + 1 &&
         library::matchesFoldedLibraryName(path.substr(path.size() - EXTENSION.size()), EXTENSION);
}

// What a row shows for a file: its name without ".epub".
std::string titleOf(const std::string& path);

// The Home row: the plugin is installed, or articles are already on the card.
bool available();

struct Entry {
  std::string name;  // file name inside FOLDER
  uint32_t added = 0;
};
std::string pathOf(const Entry& entry);

// Articles on the card, newest download first, without the ones waiting to be
// archived. Bounded, so a very full folder cannot use up the heap.
inline constexpr size_t MAX_LISTED = 200;
std::vector<Entry> list();
// File names of the articles that follow `path` in that list.
std::vector<std::string> namesAfter(const std::string& path, size_t maxCount);

// --- plugin state ---
enum class Setup : uint8_t { NoPlugin, NotSignedIn, Ready };
Setup setup();
// Where Readeck is and the token the plugin keeps for it. False when signed out.
struct Account {
  std::string server, token;
};
bool loadAccount(Account& account);

// What Home > Articles opens the Readeck catalog for.
enum class Visit : uint8_t { Browse, Sync, SyncOptions };

// --- archiving ---
// Archiving works offline: the article leaves the list at once, and its file
// stays on the card until Readeck has confirmed, so an interrupted send loses
// nothing. The queue is a small text file, one "<bookmark id><TAB><path>" a line.
enum class ArchiveResult : uint8_t {
  Queued,
  NotFromReadeck,  // no sidecar, so there is no bookmark to archive
  QueueFull,
  SaveFailed,
};
// The Readeck bookmark an article belongs to, from its sidecar, or empty.
std::string bookmarkId(const std::string& path);
// It has one, so it can be archived.
bool hasBookmark(const std::string& path);
// Archived here, and Readeck does not know yet.
bool waitsToBeArchived(const std::string& path);
// This bookmark's article is on the card at `path`, and not on its way out.
bool isOnReader(const std::string& path, const std::string& bookmark);
// Where to save this bookmark's article when `path` is its usual place: another
// name if a different article with the same title is there already.
std::string placeFor(std::string path, const std::string& bookmark);
// Deletes an article with its sidecar, reading data and history.
bool removeFromCard(const std::string& path);
ArchiveResult archive(const std::string& path);
// The article was downloaded again: keep it.
void cancelArchive(const std::string& path);
size_t pendingArchives();

// Tells Readeck about queued archives, then removes those files. Needs Wi-Fi.
// Stops at the first failure and keeps the rest for the next connection.
void sendArchives(size_t maxRequests, const std::function<bool()>& shouldStop = nullptr, uint32_t timeoutMs = 10000);

}  // namespace articles
