#pragma once

#include <cstdint>
#include <string>

// The place a sync left behind for one book: "<cache>/sync_undo.bin". After Use
// server that is where this reader was; after Keep local, where the server was.
// Undo Sync Choice in the reader menu opens the book there and keeps the place
// it came from in the same file, so choosing it again goes back.
struct SyncUndo {
  uint16_t spine = 0;
  uint16_t page = 0;
  uint16_t pageCount = 0;  // pages in that chapter, as laid out then
  bool hasTextOffset = false;
  uint32_t textOffset = 0;  // survives a change of font or margins

  static bool available(const std::string& bookPath);
  static bool read(const std::string& bookPath, SyncUndo& out);
  // Writes only into an existing cache folder: never-opened books get none.
  static bool write(const std::string& bookPath, const SyncUndo& place);
};
