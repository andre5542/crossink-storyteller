#include "SyncSeen.h"

#include <HalStorage.h>
#include <Logging.h>

#include <cmath>

#include "BookSyncFile.h"
#include "SyncFiles.h"

namespace {
constexpr uint8_t FILE_VERSION = 1;

std::string filePath(const std::string& bookPath) {
  const std::string cache = BookSyncFile::cachePathFor(bookPath);
  return cache.empty() ? cache : cache + "/sync_seen.bin";
}
}  // namespace

uint32_t SyncSeen::placeKey(const std::string& xpath) { return SyncFiles::crc(xpath.data(), xpath.size(), 0); }

bool SyncSeen::sameServerPlace(const float percentage, const std::string& xpath) const {
  // The server stores the percentage as text, so allow for its rounding.
  return serverPlace == placeKey(xpath) && std::fabs(serverPercentage - percentage) <= 0.001f;
}

bool SyncSeen::sameReaderPlace(const int spineIndex, const int pageNumber, const int pages) const {
  return spine == spineIndex && page == pageNumber && pageCount == pages;
}

bool SyncSeen::read(const std::string& bookPath, SyncSeen& out) {
  const std::string path = filePath(bookPath);
  if (path.empty()) return false;
  SyncFiles::Reader reader(path.c_str());
  if (reader.open() == SyncFiles::Reader::Source::None) return false;
  uint8_t version = 0;
  SyncSeen record;
  if (!reader.pod(version) || version != FILE_VERSION || !reader.pod(record.serverPercentage) ||
      !reader.pod(record.serverPlace) || !reader.pod(record.spine) || !reader.pod(record.page) ||
      !reader.pod(record.pageCount)) {
    return false;
  }
  out = record;
  return true;
}

bool SyncSeen::write(const std::string& bookPath, const SyncSeen& record) {
  const std::string cache = BookSyncFile::cachePathFor(bookPath);
  if (cache.empty() || !Storage.exists(cache.c_str())) return false;
  const std::string path = filePath(bookPath);
  SyncFiles::Writer writer(path.c_str());
  if (writer.open() && writer.pod(FILE_VERSION) && writer.pod(record.serverPercentage) &&
      writer.pod(record.serverPlace) && writer.pod(record.spine) && writer.pod(record.page) &&
      writer.pod(record.pageCount) && writer.commit()) {
    return true;
  }
  LOG_ERR("KOSync", "Cannot save the synced position: %s", path.c_str());
  return false;
}
