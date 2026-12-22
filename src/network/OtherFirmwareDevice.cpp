// Flash side of "Other firmware" on the device (see OtherFirmware.h). The
// simulator has its own version in src/simulator/SimOtherFirmware.cpp.

#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#include <esp_partition.h>

#include <cstring>

#include "FirmwareFlasher.h"
#include "OtaBootSwitch.h"
#include "OtherFirmware.h"
#include "OtherFirmwareShim.h"
#include "ReturnShimBlob.h"

namespace other_firmware {

namespace {
// The return shim install: a patched copy of the shim and the image stream.
// Heap-allocated once per install (about 1.1 KB, mostly the shim copy).
struct ShimTransform {
  uint8_t shim[return_shim::kSize];
  uint32_t otadataOffset = 0;
  HalFile* file = nullptr;
  other_firmware_shim::Plan plan;
  other_firmware_shim::PatchedImage image;
};

bool readAt(void* ctx, size_t offset, uint8_t* dst, size_t len) {
  auto* t = static_cast<ShimTransform*>(ctx);
  return t->file->seek(offset) && t->file->read(dst, len) == static_cast<int>(len);
}

size_t beginShim(void* ctx, HalFile& file, size_t slotSize) {
  auto* t = static_cast<ShimTransform*>(ctx);
  t->file = &file;
  uint8_t header[24];
  if (!readAt(t, 0, header, sizeof(header))) return 0;
  uint32_t entry;
  std::memcpy(&entry, header + 4, sizeof(entry));
  std::memcpy(t->shim, return_shim::kCode, sizeof(t->shim));
  if (!other_firmware_shim::patchWord(t->shim, sizeof(t->shim), return_shim::kEntryPatchOffset, entry) ||
      !other_firmware_shim::patchWord(t->shim, sizeof(t->shim), return_shim::kOtadataPatchOffset, t->otadataOffset)) {
    LOG_ERR("OTHERFW", "Could not prepare the return shim");
    return 0;
  }
  t->plan = other_firmware_shim::plan(readAt, t, file.fileSize(), slotSize, t->shim, sizeof(t->shim));
  if (!t->plan.ok) {
    LOG_INF("OTHERFW", "Installing without the return shim: %s", t->plan.reason);
    return 0;
  }
  if (!t->image.begin(readAt, t, t->plan, t->shim, sizeof(t->shim))) return 0;
  return t->image.size();
}

int readShim(void* ctx, uint8_t* dst, size_t len) { return static_cast<ShimTransform*>(ctx)->image.read(dst, len); }
}  // namespace

bool spareSlotAvailable() { return firmware_flash::spareSlot() != nullptr; }

size_t spareSlotSize() {
  const esp_partition_t* spare = firmware_flash::spareSlot();
  return spare ? spare->size : 0;
}

firmware_flash::Result verifyDownload(const char* path, const char* sha256Hex) {
  using firmware_flash::Result;
  const size_t slotSize = spareSlotSize();
  if (slotSize == 0) return Result::NO_PARTITION;
  HalFile file;
  if (!Storage.openFileForRead("OTHERFW", path, file) || !file) return Result::OPEN_FAIL;
  firmware_flash::ValidatedImage image;
  Result result = firmware_flash::validateOpenImageFile(file, slotSize, image);
  if (result == Result::OK && !digestMatches(image.sha256, sha256Hex)) result = Result::BAD_SHA;
  if (result == Result::OK) {
    // Same object and size as the install; only the plan matters here.
    auto transform = makeUniqueNoThrow<ShimTransform>();
    if (!transform) {
      result = Result::OOM;
    } else if (beginShim(transform.get(), file, slotSize) == 0) {
      LOG_ERR("OTHERFW", "This image cannot take the return shim");
      result = Result::BAD_SEGMENTS;
    }
  }
  file.close();
  return result;
}

bool readSpareInfo(AppInfo& out) {
  out = AppInfo{};
  const esp_partition_t* spare = firmware_flash::spareSlot();
  if (!spare) return false;
  // 288 bytes once, from a settings screen; see readFileInfo.
  uint8_t buf[kProbeBytes];
  if (esp_partition_read(spare, 0, buf, sizeof(buf)) != ESP_OK) {
    LOG_ERR("OTHERFW", "Could not read the spare slot header");
    return false;
  }
  return parseAppInfo(buf, sizeof(buf), out);
}

firmware_flash::Result prepareSpare(const char* path, firmware_flash::ProgressCb onProgress, void* ctx, bool* flashed,
                                    bool* withShim) {
  if (withShim) *withShim = false;
  const esp_partition_t* otadata =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, nullptr);
  auto transform = makeUniqueNoThrow<ShimTransform>();
  if (!otadata || !transform) {
    LOG_ERR("OTHERFW", "Return shim unavailable (otadata=%d memory=%d)", otadata ? 1 : 0, transform ? 1 : 0);
    return firmware_flash::prepareSpareFromSdPath(path, onProgress, ctx, flashed);
  }
  transform->otadataOffset = otadata->address;
  const firmware_flash::ImageTransform hook{beginShim, readShim, transform.get()};
  bool shimmed = false;
  const auto result = firmware_flash::prepareSpareFromSdPath(path, onProgress, ctx, flashed, &hook, &shimmed);
  if (result == firmware_flash::Result::OK && withShim) *withShim = shimmed;
  if (result == firmware_flash::Result::OK && shimmed) {
    LOG_INF("OTHERFW", "Return shim at 0x%08x, original entry 0x%08x",
            static_cast<unsigned>(transform->plan.shimAddress), static_cast<unsigned>(transform->plan.originalEntry));
  }
  return result;
}

bool selectSpareForNextBoot(const bool withShim) {
  const esp_partition_t* spare = firmware_flash::spareSlot();
  if (!spare) return false;
  if (!ota_boot::switchTo(spare, withShim ? ota_boot::kOtaImgUndefined : ota_boot::kOtaImgNew)) {
    LOG_ERR("OTHERFW", "Could not select the spare slot for the next start");
    return false;
  }
  LOG_INF("OTHERFW", "Next start: %s (return shim %s)", spare->label, withShim ? "on" : "off");
  return true;
}

}  // namespace other_firmware
