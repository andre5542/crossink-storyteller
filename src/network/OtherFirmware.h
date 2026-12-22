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

// --- Platform layer (OtherFirmwareDevice.cpp on the device,
// src/simulator/SimOtherFirmware.cpp in the simulator) ---

// False on layouts without a safe spare app slot.
bool spareSlotAvailable();
bool readSpareInfo(AppInfo& out);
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
