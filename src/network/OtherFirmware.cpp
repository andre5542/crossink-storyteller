// SD-card side of "Other firmware" (see OtherFirmware.h): the remembered
// choice and reading an image file's descriptor. Built for the device and the
// simulator alike; the flash side lives in OtherFirmwareDevice.cpp and
// src/simulator/SimOtherFirmware.cpp.

#include "OtherFirmware.h"

#include <HalStorage.h>
#include <Logging.h>

#include <cstdio>
#include <cstring>

namespace other_firmware {

namespace {
constexpr size_t kMaxChoiceLen = 255;

constexpr char kKeptFolder[] = "/.crosspoint/kept";
// Written last: without it the copies are cut short (power lost while keeping
// them) and the other firmware never started, so the originals are the good ones.
constexpr char kKeptComplete[] = "/.crosspoint/kept/complete";
// CrossInk's own settings are in crossink-settings.json, which the others leave alone.
constexpr const char* kSharedFiles[] = {"koreader.json", "wifi.json", "opds.json", "recent.json", "state.json"};

void sharedPath(char (&out)[48], const char* name) { snprintf(out, sizeof(out), "/.crosspoint/%s", name); }
void keptPath(char (&out)[48], const char* name) { snprintf(out, sizeof(out), "%s/%s", kKeptFolder, name); }

// Small JSON files, on a screen about to restart or at startup: 256 bytes at a
// time on the stack rather than an allocation.
bool copyFile(const char* from, const char* to) {
  HalFile in;
  HalFile out;
  if (!Storage.openFileForRead("OTHERFW", from, in) || !in) return false;
  if (!Storage.openFileForWrite("OTHERFW", to, out) || !out) {
    in.close();
    return false;
  }
  uint8_t buf[256];
  bool ok = true;
  for (int got = in.read(buf, sizeof(buf)); ok && got > 0; got = in.read(buf, sizeof(buf)))
    ok = out.write(buf, got) == static_cast<size_t>(got);
  ok = ok && out.fileSize() == in.fileSize();
  in.close();
  out.close();
  return ok;
}
}  // namespace

bool keepSharedFiles() {
  discardKeptFiles();
  if (!Storage.ensureDirectoryExists(kKeptFolder)) return false;
  char from[48];
  char to[48];
  for (const char* name : kSharedFiles) {
    sharedPath(from, name);
    keptPath(to, name);
    if (Storage.exists(from) && !copyFile(from, to)) {
      LOG_ERR("OTHERFW", "Could not keep %s", from);
      discardKeptFiles();
      return false;
    }
  }
  HalFile mark;
  const uint8_t complete = 1;
  const bool marked = Storage.openFileForWrite("OTHERFW", kKeptComplete, mark) && mark && mark.write(&complete, 1) == 1;
  mark.close();
  if (!marked) {
    LOG_ERR("OTHERFW", "Could not finish keeping CrossInk's files");
    discardKeptFiles();
  }
  return marked;
}

void discardKeptFiles() {
  if (Storage.exists(kKeptFolder)) Storage.removeDir(kKeptFolder);
}

void restoreSharedFiles() {
  if (!Storage.exists(kKeptFolder)) return;
  if (!Storage.exists(kKeptComplete)) {
    LOG_ERR("OTHERFW", "Discarding unfinished copies of CrossInk's files");
    discardKeptFiles();
    return;
  }
  char kept[48];
  char shared[48];
  char staged[56];
  bool ok = true;
  for (const char* name : kSharedFiles) {
    keptPath(kept, name);
    if (!Storage.exists(kept)) continue;
    sharedPath(shared, name);
    snprintf(staged, sizeof(staged), "%s.kept", shared);
    // The kept copy goes last, so a power cut here only repeats this step.
    if (copyFile(kept, staged) && (!Storage.exists(shared) || Storage.remove(shared)) &&
        Storage.rename(staged, shared)) {
      Storage.remove(kept);
    } else {
      LOG_ERR("OTHERFW", "Could not put back %s", shared);
      ok = false;
    }
  }
  if (ok) discardKeptFiles();
  LOG_INF("OTHERFW", "Back from the other firmware: CrossInk's files %s", ok ? "restored" : "partly restored");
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
