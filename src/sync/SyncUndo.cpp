#include "SyncUndo.h"

#include <HalStorage.h>
#include <Logging.h>

#include "BookSyncFile.h"
#include "SyncFiles.h"

namespace {
constexpr uint8_t FILE_VERSION = 1;

std::string filePath(const std::string& bookPath) {
  const std::string cache = BookSyncFile::cachePathFor(bookPath);
  return cache.empty() ? cache : cache + "/sync_undo.bin";
}
}  // namespace

bool SyncUndo::available(const std::string& bookPath) {
  SyncUndo place;
  return read(bookPath, place);
}

bool SyncUndo::read(const std::string& bookPath, SyncUndo& out) {
  const std::string path = filePath(bookPath);
  if (path.empty()) return false;
  SyncFiles::Reader reader(path.c_str());
  if (reader.open() == SyncFiles::Reader::Source::None) return false;
  uint8_t version = 0;
  uint8_t hasTextOffset = 0;
  SyncUndo place;
  if (!reader.pod(version) || version != FILE_VERSION || !reader.pod(place.spine) || !reader.pod(place.page) ||
      !reader.pod(place.pageCount) || !reader.pod(hasTextOffset) || !reader.pod(place.textOffset)) {
    return false;
  }
  place.hasTextOffset = hasTextOffset != 0;
  out = place;
  return true;
}

bool SyncUndo::write(const std::string& bookPath, const SyncUndo& place) {
  const std::string cache = BookSyncFile::cachePathFor(bookPath);
  if (cache.empty() || !Storage.exists(cache.c_str())) return false;
  const std::string path = filePath(bookPath);
  const uint8_t hasTextOffset = place.hasTextOffset ? 1 : 0;
  SyncFiles::Writer writer(path.c_str());
  if (writer.open() && writer.pod(FILE_VERSION) && writer.pod(place.spine) && writer.pod(place.page) &&
      writer.pod(place.pageCount) && writer.pod(hasTextOffset) && writer.pod(place.textOffset) && writer.commit()) {
    return true;
  }
  LOG_ERR("KOSync", "Cannot save the place before the sync: %s", path.c_str());
  return false;
}
