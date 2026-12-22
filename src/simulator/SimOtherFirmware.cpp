// Simulator version of the "Other firmware" flash layer (see
// network/OtherFirmware.h). The native simulator has no flash, so the spare
// slot is a file on the simulated SD card. Real image validation, the slot
// write and the boot record are covered by test/other_firmware against the
// device code.

#if defined(SIMULATOR)

#include <HalStorage.h>
#include <Logging.h>

#include <cstring>
#include <memory>

#include "network/OtherFirmware.h"

namespace other_firmware {

namespace {
constexpr char kSpareFile[] = "/.crosspoint/sim-spare-slot.bin";
constexpr char kNextBootFile[] = "/.crosspoint/sim-next-boot.txt";
constexpr size_t kSlotSize = 0x640000;  // partitions.csv app0/app1
constexpr size_t kChunk = 4096;

bool filesEqual(const char* a, const char* b, size_t size, uint8_t* bufA, uint8_t* bufB) {
  HalFile fa;
  HalFile fb;
  if (!Storage.openFileForRead("OTHERFW", a, fa) || !Storage.openFileForRead("OTHERFW", b, fb)) return false;
  bool same = fa.fileSize() == size && fb.fileSize() == size;
  for (size_t pos = 0; same && pos < size; pos += kChunk) {
    const size_t want = std::min(kChunk, size - pos);
    same = fa.read(bufA, want) == static_cast<int>(want) && fb.read(bufB, want) == static_cast<int>(want) &&
           std::memcmp(bufA, bufB, want) == 0;
  }
  fa.close();
  fb.close();
  return same;
}
}  // namespace

bool spareSlotAvailable() { return true; }

bool readSpareInfo(AppInfo& out) { return readFileInfo(kSpareFile, out); }

// The simulator copies the file as is: the return shim is for the ESP32-C3.
firmware_flash::Result prepareSpare(const char* path, firmware_flash::ProgressCb onProgress, void* ctx, bool* flashed,
                                    bool* withShim) {
  using firmware_flash::Result;
  if (flashed) *flashed = false;
  if (withShim) *withShim = false;
  HalFile src;
  if (!Storage.openFileForRead("OTHERFW", path, src) || !src) return Result::OPEN_FAIL;
  const size_t size = src.fileSize();
  if (size > kSlotSize) {
    src.close();
    return Result::TOO_LARGE;
  }
  if (size < 64 * 1024) {
    src.close();
    return Result::TOO_SMALL;
  }
  uint8_t probe[kProbeBytes];
  AppInfo info;
  if (src.read(probe, sizeof(probe)) != static_cast<int>(sizeof(probe)) || probe[0] != 0xE9) {
    src.close();
    return Result::BAD_MAGIC;
  }
  if (!parseAppInfo(probe, sizeof(probe), info)) LOG_INF("OTHERFW", "[SIM] image has no app descriptor");
  src.close();

  std::unique_ptr<uint8_t[]> bufA(new (std::nothrow) uint8_t[kChunk]);
  std::unique_ptr<uint8_t[]> bufB(new (std::nothrow) uint8_t[kChunk]);
  if (!bufA || !bufB) return Result::OOM;
  if (filesEqual(path, kSpareFile, size, bufA.get(), bufB.get())) {
    LOG_INF("OTHERFW", "[SIM] spare slot already holds %s", path);
    if (onProgress) onProgress(size, size, ctx);
    return Result::OK;
  }

  Storage.ensureDirectoryExists("/.crosspoint");
  HalFile in;
  HalFile out;
  if (!Storage.openFileForRead("OTHERFW", path, in) || !Storage.openFileForWrite("OTHERFW", kSpareFile, out)) {
    return Result::WRITE_FAIL;
  }
  size_t done = 0;
  while (done < size) {
    const size_t want = std::min(kChunk, size - done);
    if (in.read(bufA.get(), want) != static_cast<int>(want) || out.write(bufA.get(), want) != want) {
      in.close();
      out.close();
      return Result::WRITE_FAIL;
    }
    done += want;
    if (onProgress) onProgress(done, size, ctx);
    // Pace like the device's erase + write so progress screens are visible.
    delay(1);
  }
  in.close();
  out.close();
  if (flashed) *flashed = true;
  LOG_INF("OTHERFW", "[SIM] copied %s into the spare slot (%u bytes)", path, static_cast<unsigned>(size));
  return Result::OK;
}

bool selectSpareForNextBoot(bool /*withShim*/) {
  AppInfo info;
  readSpareInfo(info);
  char label[80];
  formatLabel(info, kSpareFile, label, sizeof(label));
  LOG_INF("OTHERFW", "[SIM] next start would run %s from the spare slot", label);
  HalFile f;
  if (Storage.openFileForWrite("OTHERFW", kNextBootFile, f)) {
    f.write(reinterpret_cast<const uint8_t*>(label), std::strlen(label));
    f.close();
  }
  return true;
}

}  // namespace other_firmware

#endif  // SIMULATOR
