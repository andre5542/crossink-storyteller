#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "FirmwareFlasher.h"

// "Other firmware": run a second firmware (for example eenk) from the spare
// OTA slot while CrossInk stays installed in the running slot.
//
// The X3/X4 flash has exactly two app slots. CrossInk runs from one; the other
// is the spare an OTA update writes into. This module copies a firmware image
// from the SD card into the spare slot without switching to it, and switches
// for one start when the user asks. An OTA update later overwrites the spare
// slot with the new CrossInk, so the chosen SD file is remembered and copied
// back the next time the user starts it.
//
// Returning to CrossInk is the other firmware's job: see docs/other-firmware.md.

namespace other_firmware {

// Bytes to read from the start of an image or slot to parse its esp_app_desc_t:
// 24-byte image header + 8-byte first segment header + 256-byte descriptor.
constexpr size_t kAppDescOffset = 32;
constexpr size_t kAppDescSize = 256;
constexpr size_t kProbeBytes = kAppDescOffset + kAppDescSize;

struct AppInfo {
  bool valid = false;
  char name[33] = {};
  char version[33] = {};
  uint8_t elfSha256[32] = {};

  // Prebuilt Arduino-ESP32 cores name every sketch "arduino-lib-builder".
  bool hasName() const;
  // Same build: the ELF digest esptool stamps into the descriptor.
  bool sameBuild(const AppInfo& other) const;
};

// Parse the image header and esp_app_desc_t at the start of an image or slot.
// Pure; no I/O. Returns false for anything that is not an app image.
bool parseAppInfo(const uint8_t* buf, size_t len, AppInfo& out);

// "eenk v0.4.0", or the file's base name when the image carries no name.
void formatLabel(const AppInfo& info, const char* path, char* out, size_t outSize);

// The SD file last installed through this screen (kept on the SD card).
constexpr char kChoicePath[] = "/.crosspoint/other-firmware.txt";
bool loadChoice(std::string& path);
bool saveChoice(const char* path);

// Read the descriptor of an image file on the SD card.
bool readFileInfo(const char* path, AppInfo& out);

// True when the spare slot currently holds the remembered firmware, i.e. an
// OTA update would overwrite it. Cheap: compares the two descriptors.
bool spareHoldsChoice();

// Firmwares made from CrossPoint keep their own version of a few small CrossInk
// files (sync account, Wi-Fi, recent books, current book) under the same names
// and drop what they do not know, such as the Storyteller sign-in. keep copies
// them aside before another firmware starts; restore puts them back the next
// time CrossInk starts, before it reads them, and does nothing otherwise.
bool keepSharedFiles();
void discardKeptFiles();
void restoreSharedFiles();

// "<tag>\n<sha256>\n", kept beside a downloaded file. Pure.
bool parseStamp(const char* text, size_t len, char* tag, size_t tagSize, char* sha256, size_t shaSize);
bool isSha256Text(const char* text);
// `digest` equals the 64-digit hex string (either case). Pure.
bool digestMatches(const uint8_t digest[32], const char* hex);

// --- Platform layer (OtherFirmwareDevice.cpp on the device,
// src/simulator/SimOtherFirmware.cpp in the simulator) ---

// False on layouts without a safe spare app slot.
bool spareSlotAvailable();
size_t spareSlotSize();
bool readSpareInfo(AppInfo& out);
// Check a downloaded file before it is offered: every byte against `sha256Hex`,
// the image as for an SD update (chip, segments, checksum, board tag, slot
// size), and that it can take the return shim, so there is a way back.
firmware_flash::Result verifyDownload(const char* path, const char* sha256Hex);
// Make the spare slot hold the image at `path` (copying only if it differs).
// On ESP32-C3 the copy gets the return shim (OtherFirmwareShim.h); `withShim`
// says whether it did. Never changes which slot boots.
firmware_flash::Result prepareSpare(const char* path, firmware_flash::ProgressCb onProgress, void* ctx, bool* flashed,
                                    bool* withShim);
// Point the boot record at the spare slot. The caller restarts. `withShim`
// must be what prepareSpare reported: the shim needs the entry written as
// UNDEFINED so it can mark it ABORTED later.
bool selectSpareForNextBoot(bool withShim);

}  // namespace other_firmware
