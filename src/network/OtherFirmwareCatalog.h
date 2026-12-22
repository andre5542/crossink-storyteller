#pragma once

#include <I18nKeys.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

#include "HttpDownloader.h"
#include "OtherFirmware.h"

// The firmwares "Other firmware" can download by itself (docs/other-firmware.md).
//
// Each one comes from its own project's latest GitHub release: the release
// record (read over a verified connection) gives the version, the size and the
// SHA-256 of the file, and the file is kept on the SD card so switching back to
// it later needs no download. Nothing here writes flash.

namespace other_firmware {

struct CatalogEntry {
  const char* name;       // as the project calls itself
  StrId summary;          // one line for the list
  StrId note;             // what it shares with CrossInk, shown before the download
  const char* repo;       // GitHub owner/name
  const char* asset;      // file name in the release
  const char* path;       // where the file is kept on the card
  const char* stampPath;  // its version and SHA-256, written after the file
  uint32_t typicalBytes;  // shown until the file is on the card
};

// Null and 0 on boards these builds are not for (they are ESP32-C3 images).
extern const CatalogEntry* const kCatalog;
extern const uint8_t kCatalogSize;

enum class EntryState : uint8_t { NotDownloaded, OnCard, Installed };

struct EntryStatus {
  EntryState state = EntryState::NotDownloaded;
  size_t bytes = 0;
  char version[24] = {};  // release tag; empty when unknown
};

// `spare` is what readSpareInfo() returned, read once for the whole list.
void readEntryStatus(const CatalogEntry& entry, const AppInfo& spare, EntryStatus& out);

struct Release {
  char tag[24] = {};
  char sha256[65] = {};
  size_t bytes = 0;
  std::string url;
};

enum class DownloadResult : uint8_t {
  Ok,
  Cancelled,
  Network,    // see HttpDownloader::FailureInfo for the file, nothing more for the check
  NoRelease,  // no such file in the release, or no checksum or size for it
  TooLarge,   // does not fit the spare slot with the return shim added
  CardFull,
  CardError,
  Mismatch,  // the file is not the one the release describes
  Unusable,  // the right file, but not one this reader can run and come back from
  Memory,
};

using CancelCheck = std::function<bool()>;

// Ask the project for its latest release. Tries 3 times. Refuses a release
// without a size and SHA-256, or too large for the slot, before any download.
DownloadResult checkRelease(const CatalogEntry& entry, Release& out, const CancelCheck& cancelled);

// True when the card already holds exactly this release.
bool holdsRelease(const CatalogEntry& entry, const Release& release);

// Download to the card. The file replaces an older copy only once its size,
// SHA-256 and image have been checked. `failure` says why Network failed.
DownloadResult download(const CatalogEntry& entry, const Release& release, HttpDownloader::ProgressCallback progress,
                        const CancelCheck& cancelled, HttpDownloader::FailureInfo& failure);

}  // namespace other_firmware
