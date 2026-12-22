// SD-card side of "Other firmware" (see OtherFirmware.h): the remembered
// choice and reading an image file's descriptor. Built for the device and the
// simulator alike; the flash side lives in OtherFirmwareDevice.cpp and
// src/simulator/SimOtherFirmware.cpp.

#include "OtherFirmware.h"

#include <HalStorage.h>
#include <Logging.h>

#include <cstring>

namespace other_firmware {

namespace {
constexpr size_t kMaxChoiceLen = 255;
}

bool loadChoice(std::string& path) {
  path.clear();
  if (!Storage.exists(kChoicePath)) return false;
  std::string text;
  if (!Storage.readFileToString("OTHERFW", kChoicePath, kMaxChoiceLen, text)) return false;
  while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.pop_back();
  if (text.empty() || text[0] != '/') return false;
  path = text;
  return true;
}

bool saveChoice(const char* path) {
  if (!path || path[0] != '/' || std::strlen(path) > kMaxChoiceLen) return false;
  Storage.ensureDirectoryExists("/.crosspoint");
  HalFile file;
  if (!Storage.openFileForWrite("OTHERFW", kChoicePath, file) || !file) {
    LOG_ERR("OTHERFW", "Could not save choice to %s", kChoicePath);
    return false;
  }
  const size_t len = std::strlen(path);
  const bool ok = file.write(reinterpret_cast<const uint8_t*>(path), len) == len;
  file.close();
  if (!ok) LOG_ERR("OTHERFW", "Short write saving choice");
  return ok;
}

bool readFileInfo(const char* path, AppInfo& out) {
  out = AppInfo{};
  HalFile file;
  if (!path || !Storage.openFileForRead("OTHERFW", path, file) || !file) return false;
  // 288 bytes on the stack, once, from a settings screen: smaller than a heap
  // allocation's bookkeeping and gone when this returns.
  uint8_t buf[kProbeBytes];
  const int got = file.read(buf, sizeof(buf));
  file.close();
  return got == static_cast<int>(sizeof(buf)) && parseAppInfo(buf, sizeof(buf), out);
}

bool spareHoldsChoice() {
  std::string path;
  if (!loadChoice(path)) return false;
  AppInfo chosen;
  AppInfo spare;
  return readFileInfo(path.c_str(), chosen) && readSpareInfo(spare) && spare.sameBuild(chosen);
}

}  // namespace other_firmware
