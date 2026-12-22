// Flash side of "Other firmware" on the device (see OtherFirmware.h). The
// simulator has its own version in src/simulator/SimOtherFirmware.cpp.

#include <Logging.h>
#include <esp_partition.h>

#include "FirmwareFlasher.h"
#include "OtaBootSwitch.h"
#include "OtherFirmware.h"

namespace other_firmware {

bool spareSlotAvailable() { return firmware_flash::spareSlot() != nullptr; }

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

firmware_flash::Result prepareSpare(const char* path, firmware_flash::ProgressCb onProgress, void* ctx, bool* flashed) {
  return firmware_flash::prepareSpareFromSdPath(path, onProgress, ctx, flashed);
}

bool selectSpareForNextBoot() {
  const esp_partition_t* spare = firmware_flash::spareSlot();
  if (!spare) return false;
  if (!ota_boot::switchTo(spare)) {
    LOG_ERR("OTHERFW", "Could not select the spare slot for the next start");
    return false;
  }
  LOG_INF("OTHERFW", "Next start: %s", spare->label);
  return true;
}

}  // namespace other_firmware
