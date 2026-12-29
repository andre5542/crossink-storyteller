#pragma once

#include <cstdint>
#include <string>

// What this reader and the sync server last agreed on for one book:
// "<cache>/sync_seen.bin". It answers two questions the two percentages can't:
// has another device saved a position since this reader last looked, and has
// this reader been read since. Without a record the first answer is "yes", so
// a position this reader never saw is not overwritten.
struct SyncSeen {
  float serverPercentage = 0;
  uint32_t serverPlace = 0;  // CRC32 of the server's XPath
  uint16_t spine = 0;        // this reader's place at that moment
  uint16_t page = 0;
  uint16_t pageCount = 0;

  static uint32_t placeKey(const std::string& xpath);
  static bool read(const std::string& bookPath, SyncSeen& out);
  // Writes only into an existing cache folder: never-opened books get none.
  static bool write(const std::string& bookPath, const SyncSeen& record);

  bool sameServerPlace(float percentage, const std::string& xpath) const;
  bool sameReaderPlace(int spineIndex, int pageNumber, int pages) const;
};
