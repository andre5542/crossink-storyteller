// "Other firmware" on a RAM flash laid out like the X3/X4 (partitions.csv):
// copy an image into the spare slot without touching the boot record, skip the
// copy when the slot already matches, select the spare slot for one start, and
// copy again after an OTA update has put CrossInk in that slot.
#include <FirmwareFlasher.h>
#include <HalStorage.h>
#include <OtaBootSwitch.h>
#include <OtherFirmware.h>
#include <OtherFirmwareShim.h>
#include <ReturnShimBlob.h>
#include <esp_ota_ops.h>
#include <gtest/gtest.h>
#include <openssl/sha.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "../../tools/return-shim/return_policy.h"

namespace {
constexpr uint32_t kSlotSize = 0x640000;
constexpr uint32_t kSector = 4096;
esp_partition_t app0{ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, 0x10000, kSlotSize, "app0"};
esp_partition_t app1{ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, 0x650000, kSlotSize, "app1"};
esp_partition_t otadata{ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, 0xe000, 2 * kSector, "otadata"};
std::vector<uint8_t> flash0, flash1, flashOta;
const esp_partition_t* running = &app0;
unsigned erases = 0, writes = 0;

std::vector<uint8_t>& backing(const esp_partition_t* p) { return p == &app0 ? flash0 : p == &app1 ? flash1 : flashOta; }
}  // namespace

const esp_partition_t* esp_partition_find_first(uint8_t type, uint8_t subtype, const char*) {
  if (type == ESP_PARTITION_TYPE_DATA && subtype == ESP_PARTITION_SUBTYPE_DATA_OTA) return &otadata;
  if (type == ESP_PARTITION_TYPE_APP && subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0) return &app0;
  if (type == ESP_PARTITION_TYPE_APP && subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1) return &app1;
  return nullptr;
}
esp_err_t esp_partition_read(const esp_partition_t* p, size_t off, void* dst, size_t len) {
  auto& b = backing(p);
  if (off + len > b.size()) return ESP_FAIL;
  std::memcpy(dst, b.data() + off, len);
  return ESP_OK;
}
esp_err_t esp_partition_erase_range(const esp_partition_t* p, size_t off, size_t len) {
  auto& b = backing(p);
  if (off % kSector || len % kSector || off + len > b.size()) return ESP_FAIL;
  std::fill(b.begin() + off, b.begin() + off + len, 0xFF);
  ++erases;
  return ESP_OK;
}
esp_err_t esp_partition_write(const esp_partition_t* p, size_t off, const void* src, size_t len) {
  auto& b = backing(p);
  if (off + len > b.size()) return ESP_FAIL;
  const auto* s = static_cast<const uint8_t*>(src);
  for (size_t i = 0; i < len; ++i) {
    if ((b[off + i] & s[i]) != s[i]) return ESP_FAIL;  // NOR flash: write only clears bits
    b[off + i] = s[i];
  }
  ++writes;
  return ESP_OK;
}

// The ESP-IDF bootloader's choice: highest valid sequence, (seq - 1) % 2.
const esp_partition_t* bootSelection() {
  uint32_t best = 0;
  for (int i = 0; i < 2; ++i) {
    ota_boot::SelectEntry e;
    std::memcpy(&e, flashOta.data() + i * kSector, sizeof(e));
    if (e.ota_seq == 0xFFFFFFFFu || e.crc != ota_boot::computeSeqCrc(e.ota_seq)) continue;
    if (e.ota_state == ota_boot::kOtaImgInvalid || e.ota_state == ota_boot::kOtaImgAborted) continue;
    if (e.ota_seq > best) best = e.ota_seq;
  }
  if (best == 0) return &app0;
  return (best - 1) % 2 == 0 ? &app0 : &app1;
}
const esp_partition_t* esp_ota_get_running_partition() { return running; }
const esp_partition_t* esp_ota_get_boot_partition() { return bootSelection(); }
const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*) {
  return running == &app0 ? &app1 : &app0;
}
uint8_t esp_ota_get_app_partition_count() { return 2; }
int esp_ota_get_state_partition(const esp_partition_t*, esp_ota_img_states_t*) { return ESP_ERR_NOT_FOUND; }

namespace {
// A valid ESP32-C3 app image: header, one segment starting with an
// esp_app_desc_t, padding with the XOR checksum, SHA-256 trailer.
std::vector<uint8_t> makeImage(const char* name, const char* version, uint8_t seed, size_t payload = 0x30001) {
  std::vector<uint8_t> img(32 + payload, 0);
  img[0] = 0xE9;
  img[1] = 1;
  img[12] = 5;  // ESP32-C3
  img[23] = 1;  // SHA-256 appended
  const uint32_t len = static_cast<uint32_t>(payload);
  std::memcpy(&img[28], &len, sizeof(len));
  for (size_t i = 32; i < img.size(); ++i) img[i] = static_cast<uint8_t>(i * 7 + seed);
  uint8_t* desc = img.data() + 32;
  const uint32_t magic = 0xABCD5432u;
  std::memcpy(desc, &magic, 4);
  std::memset(desc + 0x10, 0, 32);
  std::memset(desc + 0x30, 0, 32);
  std::strncpy(reinterpret_cast<char*>(desc + 0x10), version, 31);
  std::strncpy(reinterpret_cast<char*>(desc + 0x30), name, 31);
  for (int i = 0; i < 32; ++i) desc[0x90 + i] = static_cast<uint8_t>(seed + i + 1);
  uint8_t checksum = 0xEF;
  for (size_t i = 32; i < img.size(); ++i) checksum ^= img[i];
  img.resize((img.size() + 16) & ~size_t(15), 0);
  img.back() = checksum;
  uint8_t digest[32];
  SHA256(img.data(), img.size(), digest);
  img.insert(img.end(), digest, digest + 32);
  return img;
}

// An image laid out like a real build: a DRAM segment starting with the app
// descriptor, then an IRAM code segment holding the entry point. The return
// shim needs a RAM segment to find free IRAM after.
std::vector<uint8_t> makeRamImage(const char* name, const char* version, uint8_t seed) {
  struct Seg {
    uint32_t addr;
    size_t len;
  };
  const Seg segs[] = {{0x3FC90000u, 0x1001}, {0x40380000u, 0x30000}};
  std::vector<uint8_t> img(24, 0);
  img[0] = 0xE9;
  img[1] = 2;
  const uint32_t entry = 0x40380010u;
  std::memcpy(&img[4], &entry, 4);
  img[12] = 5;
  img[23] = 1;
  uint8_t checksum = 0xEF;
  for (const Seg& seg : segs) {
    const size_t len = (seg.len + 3) & ~size_t(3);
    uint8_t h[8];
    std::memcpy(h, &seg.addr, 4);
    const uint32_t len32 = static_cast<uint32_t>(len);
    std::memcpy(h + 4, &len32, 4);
    img.insert(img.end(), h, h + 8);
    const size_t at = img.size();
    img.resize(at + len);
    for (size_t i = 0; i < len; ++i) img[at + i] = static_cast<uint8_t>(i * 13 + seed + seg.addr);
    if (seg.addr == 0x3FC90000u) {
      uint8_t* desc = img.data() + at;
      const uint32_t magic = 0xABCD5432u;
      std::memcpy(desc, &magic, 4);
      std::memset(desc + 0x10, 0, 64);
      std::strncpy(reinterpret_cast<char*>(desc + 0x10), version, 31);
      std::strncpy(reinterpret_cast<char*>(desc + 0x30), name, 31);
      for (int i = 0; i < 32; ++i) desc[0x90 + i] = static_cast<uint8_t>(seed + i + 1);
    }
    for (size_t i = 0; i < len; ++i) checksum ^= img[at + i];
  }
  img.resize((img.size() + 16) & ~size_t(15), 0);
  img.back() = checksum;
  uint8_t digest[32];
  SHA256(img.data(), img.size(), digest);
  img.insert(img.end(), digest, digest + 32);
  return img;
}

struct ParsedImage {
  bool ok = false;
  std::string why;
  uint32_t entry = 0;
  std::vector<std::pair<uint32_t, std::vector<uint8_t>>> segments;
  size_t size = 0;  // with the SHA trailer
};

// What the bootloader checks: segment list, XOR checksum, SHA-256 trailer.
ParsedImage parseImage(const std::vector<uint8_t>& img) {
  ParsedImage out;
  if (img.size() < 24 || img[0] != 0xE9) return out.why = "header", out;
  std::memcpy(&out.entry, &img[4], 4);
  size_t pos = 24;
  uint8_t checksum = 0xEF;
  for (int i = 0; i < img[1]; ++i) {
    if (pos + 8 > img.size()) return out.why = "segment header", out;
    uint32_t addr, len;
    std::memcpy(&addr, &img[pos], 4);
    std::memcpy(&len, &img[pos + 4], 4);
    pos += 8;
    if (pos + len > img.size()) return out.why = "segment data", out;
    out.segments.emplace_back(addr, std::vector<uint8_t>(img.begin() + pos, img.begin() + pos + len));
    for (size_t j = 0; j < len; ++j) checksum ^= img[pos + j];
    pos += len;
  }
  pos = (pos + 16) & ~size_t(15);
  if (pos > img.size() || img[pos - 1] != checksum) return out.why = "checksum", out;
  if (img[23] == 1) {
    if (pos + 32 > img.size()) return out.why = "sha missing", out;
    uint8_t digest[32];
    SHA256(img.data(), pos, digest);
    if (std::memcmp(digest, &img[pos], 32) != 0) return out.why = "sha", out;
    pos += 32;
  }
  out.size = pos;
  out.ok = true;
  return out;
}

// The value a lui/addi pair at `offset` loads.
uint32_t luiAddiValue(const std::vector<uint8_t>& code, size_t offset) {
  uint32_t lui, addi;
  std::memcpy(&lui, &code[offset], 4);
  std::memcpy(&addi, &code[offset + 4], 4);
  const int32_t lo = static_cast<int32_t>(addi) >> 20;
  return (lui & 0xFFFFF000u) + static_cast<uint32_t>(lo);
}

uint32_t newestEntryState() {
  uint32_t best = 0, state = 0;
  for (int i = 0; i < 2; ++i) {
    ota_boot::SelectEntry e;
    std::memcpy(&e, flashOta.data() + i * kSector, sizeof(e));
    if (e.ota_seq != 0xFFFFFFFFu && e.ota_seq > best) {
      best = e.ota_seq;
      state = e.ota_state;
    }
  }
  return state;
}

// What the shim does to hand back to CrossInk: clear bits of the active entry's
// state, UNDEFINED -> ABORTED, with no erase.
void shimAbortsActiveEntry() {
  uint32_t best = 0;
  int at = -1;
  for (int i = 0; i < 2; ++i) {
    ota_boot::SelectEntry e;
    std::memcpy(&e, flashOta.data() + i * kSector, sizeof(e));
    if (e.ota_seq != 0xFFFFFFFFu && e.ota_seq > best) best = e.ota_seq, at = i;
  }
  ASSERT_GE(at, 0);
  uint8_t* state = flashOta.data() + at * kSector + 24;
  const uint32_t aborted = ota_boot::kOtaImgAborted;
  uint32_t now;
  std::memcpy(&now, state, 4);
  ASSERT_EQ(now & aborted, aborted) << "NOR flash can only clear bits";
  std::memcpy(state, &aborted, 4);
}

bool slotStartsWith(const std::vector<uint8_t>& slot, const std::vector<uint8_t>& image) {
  return std::equal(image.begin(), image.end(), slot.begin());
}

class OtherFirmware : public testing::Test {
 protected:
  std::vector<uint8_t> crossink = makeImage("arduino-lib-builder", "2.1.0", 3);
  std::vector<uint8_t> other = makeImage("eenk", "v0.4.0", 90);

  void SetUp() override {
    flash0.assign(kSlotSize, 0xFF);
    flash1.assign(kSlotSize, 0xFF);
    flashOta.assign(2 * kSector, 0xFF);
    running = &app0;
    std::copy(crossink.begin(), crossink.end(), flash0.begin());
    // The previous CrossInk, left in the spare slot by the last OTA update.
    const auto previous = makeImage("arduino-lib-builder", "2.0.9", 4);
    std::copy(previous.begin(), previous.end(), flash1.begin());
    ASSERT_TRUE(ota_boot::switchTo(&app0));
    Storage.files.clear();
    Storage.files["/eenk.bin"] = other;
    erases = writes = 0;
  }
};

TEST_F(OtherFirmware, CopiesIntoSpareWithoutChangingBoot) {
  ASSERT_TRUE(other_firmware::spareSlotAvailable());
  bool flashed = false;
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, &flashed, nullptr), firmware_flash::Result::OK);
  EXPECT_TRUE(flashed);
  EXPECT_TRUE(slotStartsWith(flash1, other));
  EXPECT_TRUE(slotStartsWith(flash0, crossink));
  EXPECT_EQ(bootSelection(), &app0) << "installing must not select the other firmware";

  other_firmware::AppInfo info;
  ASSERT_TRUE(other_firmware::readSpareInfo(info));
  EXPECT_STREQ(info.name, "eenk");
  EXPECT_STREQ(info.version, "v0.4.0");
  char label[64];
  other_firmware::formatLabel(info, "/eenk.bin", label, sizeof(label));
  EXPECT_STREQ(label, "eenk v0.4.0");
}

TEST_F(OtherFirmware, SecondPrepareWritesNothing) {
  bool flashed = false;
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, &flashed, nullptr), firmware_flash::Result::OK);
  erases = writes = 0;
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, &flashed, nullptr), firmware_flash::Result::OK);
  EXPECT_FALSE(flashed);
  EXPECT_EQ(erases, 0u);
  EXPECT_EQ(writes, 0u);
}

TEST_F(OtherFirmware, SelectBootsSpareOnceStateNew) {
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, nullptr, nullptr), firmware_flash::Result::OK);
  ASSERT_TRUE(other_firmware::selectSpareForNextBoot(false));
  EXPECT_EQ(bootSelection(), &app1);
  // The newest entry is NEW, so a bootloader with rollback would fall back to
  // CrossInk unless the other firmware confirms itself.
  uint32_t best = 0;
  uint32_t state = 0xFF;
  for (int i = 0; i < 2; ++i) {
    ota_boot::SelectEntry e;
    std::memcpy(&e, flashOta.data() + i * kSector, sizeof(e));
    if (e.ota_seq != 0xFFFFFFFFu && e.ota_seq > best) {
      best = e.ota_seq;
      state = e.ota_state;
    }
  }
  EXPECT_EQ(state, ota_boot::kOtaImgNew);

  // The other firmware switching back (what docs/other-firmware.md asks of
  // it) lands on CrossInk again.
  running = &app1;
  ASSERT_TRUE(ota_boot::switchTo(&app0));
  EXPECT_EQ(bootSelection(), &app0);
}

TEST_F(OtherFirmware, OtaOverwritesSpareThenStartCopiesBack) {
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, nullptr, nullptr), firmware_flash::Result::OK);
  // CrossInk OTA: the new CrossInk goes into the spare slot and is selected.
  Storage.files["/update.bin"] = makeImage("arduino-lib-builder", "2.1.1", 5);
  ASSERT_EQ(firmware_flash::flashFromSdPath("/update.bin", nullptr, nullptr), firmware_flash::Result::OK);
  EXPECT_EQ(bootSelection(), &app1);
  EXPECT_FALSE(slotStartsWith(flash1, other));

  // After the restart CrossInk runs from app1; app0 (old CrossInk) is spare.
  running = &app1;
  other_firmware::AppInfo spare, chosen;
  ASSERT_TRUE(other_firmware::readSpareInfo(spare));
  chosen.valid = false;
  other_firmware::parseAppInfo(other.data(), other.size(), chosen);
  EXPECT_FALSE(spare.sameBuild(chosen));

  bool flashed = false;
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, &flashed, nullptr), firmware_flash::Result::OK);
  EXPECT_TRUE(flashed);
  EXPECT_TRUE(slotStartsWith(flash0, other));
  EXPECT_EQ(bootSelection(), &app1) << "copying back must not select it";
  ASSERT_TRUE(other_firmware::selectSpareForNextBoot(false));
  EXPECT_EQ(bootSelection(), &app0);
}

TEST_F(OtherFirmware, RejectsBadImagesAndLeavesSlotAlone) {
  auto broken = other;
  broken[broken.size() - 40] ^= 0x55;  // payload byte: checksum and SHA fail
  Storage.files["/broken.bin"] = broken;
  auto s3 = makeImage("other", "1", 7);
  s3[12] = 9;  // ESP32-S3 image on a C3
  Storage.files["/s3.bin"] = s3;
  const auto before = flash1;
  EXPECT_NE(other_firmware::prepareSpare("/broken.bin", nullptr, nullptr, nullptr, nullptr),
            firmware_flash::Result::OK);
  EXPECT_EQ(other_firmware::prepareSpare("/s3.bin", nullptr, nullptr, nullptr, nullptr),
            firmware_flash::Result::BAD_CHIP);
  EXPECT_EQ(other_firmware::prepareSpare("/missing.bin", nullptr, nullptr, nullptr, nullptr),
            firmware_flash::Result::OPEN_FAIL);
  EXPECT_EQ(flash1, before);
  EXPECT_EQ(bootSelection(), &app0);
}

TEST_F(OtherFirmware, RefusesWhenBootRecordIsNotOnRunningSlot) {
  ASSERT_TRUE(ota_boot::switchTo(&app1));  // a switch already pending
  EXPECT_FALSE(other_firmware::spareSlotAvailable());
  EXPECT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, nullptr, nullptr),
            firmware_flash::Result::NO_PARTITION);
}

// The copy installed with the return shim: every original segment kept byte for
// byte, one IRAM segment added after the RAM the image uses, entry moved to it,
// checksum and SHA-256 valid, descriptor still first. The SD file is unchanged.
TEST_F(OtherFirmware, InstallsShimmedCopy) {
  const auto original = makeRamImage("eenk", "v0.5.0", 21);
  Storage.files["/eenk.bin"] = original;
  bool flashed = false, withShim = false;
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, &flashed, &withShim),
            firmware_flash::Result::OK);
  EXPECT_TRUE(flashed);
  ASSERT_TRUE(withShim);
  EXPECT_EQ(Storage.files["/eenk.bin"], original);

  const ParsedImage before = parseImage(original);
  const ParsedImage after = parseImage(flash1);
  ASSERT_TRUE(before.ok) << before.why;
  ASSERT_TRUE(after.ok) << after.why;
  ASSERT_EQ(after.segments.size(), before.segments.size() + 1);
  for (size_t i = 0; i < before.segments.size(); ++i) EXPECT_EQ(after.segments[i], before.segments[i]) << i;
  const auto& shim = after.segments.back();
  EXPECT_EQ(after.entry, shim.first);
  // Past the code segment (0x40380000 + 0x30000) and the DRAM segment's
  // IRAM alias, 16-byte aligned, below the bootloader's area.
  EXPECT_EQ(shim.first, 0x403B0000u);
  EXPECT_LT(shim.first + shim.second.size(), other_firmware_shim::kShimLimit);
  ASSERT_EQ(shim.second.size(), return_shim::kSize);
  EXPECT_EQ(luiAddiValue(shim.second, return_shim::kEntryPatchOffset), before.entry);
  EXPECT_EQ(luiAddiValue(shim.second, return_shim::kOtadataPatchOffset), otadata.address);

  other_firmware::AppInfo info;
  ASSERT_TRUE(other_firmware::readSpareInfo(info));
  EXPECT_STREQ(info.name, "eenk");
  EXPECT_EQ(bootSelection(), &app0);

  erases = writes = 0;
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, &flashed, &withShim),
            firmware_flash::Result::OK);
  EXPECT_FALSE(flashed) << "the same copy must not be written twice";
  EXPECT_TRUE(withShim);
  EXPECT_EQ(writes, 0u);
}

// Launch with the shim: the entry is UNDEFINED so the shim can mark it ABORTED
// without an erase, and the bootloader then falls back to CrossInk.
TEST_F(OtherFirmware, ShimHandsBackThroughAbortedEntry) {
  Storage.files["/eenk.bin"] = makeRamImage("eenk", "v0.5.0", 21);
  bool withShim = false;
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, nullptr, &withShim),
            firmware_flash::Result::OK);
  ASSERT_TRUE(withShim);
  ASSERT_TRUE(other_firmware::selectSpareForNextBoot(true));
  EXPECT_EQ(bootSelection(), &app1);
  EXPECT_EQ(newestEntryState(), ota_boot::kOtaImgUndefined);

  shimAbortsActiveEntry();
  EXPECT_EQ(bootSelection(), &app0);

  // Back in CrossInk, starting the other firmware again still works.
  ASSERT_TRUE(other_firmware::selectSpareForNextBoot(true));
  EXPECT_EQ(bootSelection(), &app1);
}

// Images the shim cannot take (no RAM segment) install unchanged, as before.
TEST_F(OtherFirmware, InstallsPlainCopyWhenShimDoesNotFit) {
  bool withShim = true;
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, nullptr, &withShim),
            firmware_flash::Result::OK);
  EXPECT_FALSE(withShim);
  EXPECT_TRUE(slotStartsWith(flash1, other));
}

TEST(ReturnPolicy, StaysOnNormalStartsAndReturnsOnButtonOrCrash) {
  const uint32_t none = 0;
  auto hint = [](uint32_t h) { return h | h << 16 | 0x80000000u; };
  EXPECT_EQ(return_policy_decide(RS_CHIP_POWER_ON, none, 0), STAY_IN_OTHER);
  EXPECT_EQ(return_policy_decide(RS_CORE_DEEP_SLEEP, none, 0), STAY_IN_OTHER);
  EXPECT_EQ(return_policy_decide(RS_CORE_SW, hint(HINT_SW), 0), STAY_IN_OTHER);
  EXPECT_EQ(return_policy_decide(RS_CPU0_SW, hint(HINT_SW), 0), STAY_IN_OTHER);
  EXPECT_EQ(return_policy_decide(RS_CORE_SW, none, 0), STAY_IN_OTHER);
  EXPECT_EQ(return_policy_decide(RS_SYS_BROWN_OUT, none, 0), STAY_IN_OTHER);

  EXPECT_EQ(return_policy_decide(RS_CHIP_POWER_ON, none, 1), RETURN_TO_CROSSINK);
  EXPECT_EQ(return_policy_decide(RS_CORE_DEEP_SLEEP, none, 1), RETURN_TO_CROSSINK);
  EXPECT_EQ(return_policy_decide(RS_CORE_SW, hint(HINT_PANIC), 0), RETURN_TO_CROSSINK);
  EXPECT_EQ(return_policy_decide(RS_CORE_SW, hint(HINT_TASK_WDT), 0), RETURN_TO_CROSSINK);
  EXPECT_EQ(return_policy_decide(RS_CPU0_SW, hint(HINT_INT_WDT), 0), RETURN_TO_CROSSINK);
  for (uint32_t r : {RS_CORE_MWDT0, RS_CORE_MWDT1, RS_CORE_RTC_WDT, RS_CPU0_MWDT0, RS_CPU0_RTC_WDT, RS_SYS_RTC_WDT,
                     RS_CPU0_MWDT1, RS_SYS_SUPER_WDT, RS_SYS_CLK_GLITCH}) {
    EXPECT_EQ(return_policy_decide(r, none, 0), RETURN_TO_CROSSINK) << r;
  }
  // A hint is only trusted when both halves and the flag agree.
  EXPECT_EQ(return_policy_decide(RS_CORE_SW, HINT_PANIC, 0), STAY_IN_OTHER);
  EXPECT_EQ(return_policy_decide(RS_CORE_SW, HINT_PANIC | HINT_SW << 16 | 0x80000000u, 0), STAY_IN_OTHER);
}

TEST(OtherFirmwareInfo, ParsesAndLabels) {
  const auto img = makeImage("arduino-lib-builder", "3.3.0", 1);
  other_firmware::AppInfo info;
  ASSERT_TRUE(other_firmware::parseAppInfo(img.data(), img.size(), info));
  EXPECT_FALSE(info.hasName());
  char label[64];
  other_firmware::formatLabel(info, "/fw/notes-writer.bin", label, sizeof(label));
  EXPECT_STREQ(label, "notes-writer.bin");
  std::vector<uint8_t> junk(400, 0xE9);
  EXPECT_FALSE(other_firmware::parseAppInfo(junk.data(), junk.size(), info));
  EXPECT_FALSE(other_firmware::parseAppInfo(img.data(), 100, info));
}

// The real eenk release for X3/X4, when EENK_FIRMWARE points at it (CI
// downloads it; the test is skipped without it).
std::string sha256Of(const std::vector<uint8_t>& data) {
  uint8_t digest[32];
  SHA256(data.data(), data.size(), digest);
  char hex[65];
  for (int i = 0; i < 32; ++i) snprintf(hex + i * 2, 3, "%02x", digest[i]);
  return hex;
}

// A download is offered only when it is the release's file, is for this chip,
// fits, and leaves a way back.
TEST_F(OtherFirmware, VerifiesDownloads) {
  using firmware_flash::Result;
  const auto good = makeRamImage("eenk", "v1", 3);
  Storage.files["/firmware/eenk.bin"] = good;
  const std::string sum = sha256Of(good);
  EXPECT_EQ(other_firmware::verifyDownload("/firmware/eenk.bin", sum.c_str()), Result::OK);
  std::string upper = sum;
  for (char& c : upper) c = static_cast<char>(toupper(c));
  EXPECT_EQ(other_firmware::verifyDownload("/firmware/eenk.bin", upper.c_str()), Result::OK);
  // Another valid firmware than the one the release describes.
  EXPECT_EQ(other_firmware::verifyDownload("/firmware/eenk.bin", sha256Of(makeRamImage("eenk", "v2", 4)).c_str()),
            Result::BAD_SHA);
  EXPECT_EQ(other_firmware::verifyDownload("/firmware/eenk.bin", ""), Result::BAD_SHA);
  EXPECT_EQ(other_firmware::verifyDownload("/firmware/none.bin", sum.c_str()), Result::OPEN_FAIL);

  // The release's own file, checksum and all, but not one for this reader.
  auto s3 = good;
  s3[12] = 9;
  Storage.files["/firmware/s3.bin"] = s3;
  EXPECT_EQ(other_firmware::verifyDownload("/firmware/s3.bin", sha256Of(s3).c_str()), Result::BAD_CHIP);
  // No RAM segment: the return shim has nowhere to go.
  const auto noShim = makeImage("flat", "v1", 5);
  Storage.files["/firmware/flat.bin"] = noShim;
  EXPECT_NE(other_firmware::verifyDownload("/firmware/flat.bin", sha256Of(noShim).c_str()), Result::OK);
  // Cut short.
  auto cut = good;
  cut.resize(cut.size() - 4096);
  Storage.files["/firmware/cut.bin"] = cut;
  EXPECT_NE(other_firmware::verifyDownload("/firmware/cut.bin", sha256Of(cut).c_str()), Result::OK);
  EXPECT_EQ(writes, 0u);
  EXPECT_EQ(erases, 0u);
}

TEST(OtherFirmwareFiles, KeepsCrossInkFilesWhileAnotherFirmwareRuns) {
  Storage.files.clear();
  const auto put = [](const char* path, const std::string& text) {
    Storage.files[path] = std::vector<uint8_t>(text.begin(), text.end());
  };
  const auto get = [](const char* path) {
    const auto it = Storage.files.find(path);
    return it == Storage.files.end() ? std::string("<none>") : std::string(it->second.begin(), it->second.end());
  };
  const std::string account = "{\"token_obf\":\"" + std::string(700, 'x') + "\"}";
  put("/.crosspoint/koreader.json", account);
  put("/.crosspoint/state.json", "{\"openEpubPath\":\"/a.epub\"}");
  put("/.crosspoint/crossink-settings.json", "{\"mine\":1}");
  // An ordinary start of CrossInk has nothing to put back.
  other_firmware::restoreSharedFiles();
  EXPECT_EQ(get("/.crosspoint/koreader.json"), account);

  ASSERT_TRUE(other_firmware::keepSharedFiles());
  // The other firmware drops the token, writes its own state, adds a network.
  put("/.crosspoint/koreader.json", "{\"username\":\"\"}");
  put("/.crosspoint/state.json", "{\"openEpubPath\":\"/pet.epub\"}");
  put("/.crosspoint/settings.json", "{\"theirs\":1}");
  other_firmware::restoreSharedFiles();
  EXPECT_EQ(get("/.crosspoint/koreader.json"), account);
  EXPECT_EQ(get("/.crosspoint/state.json"), "{\"openEpubPath\":\"/a.epub\"}");
  EXPECT_EQ(get("/.crosspoint/crossink-settings.json"), "{\"mine\":1}");
  EXPECT_EQ(get("/.crosspoint/settings.json"), "{\"theirs\":1}");
  EXPECT_FALSE(Storage.exists("/.crosspoint/kept"));
  // Only once: what CrossInk writes afterwards stays.
  put("/.crosspoint/state.json", "{\"openEpubPath\":\"/b.epub\"}");
  other_firmware::restoreSharedFiles();
  EXPECT_EQ(get("/.crosspoint/state.json"), "{\"openEpubPath\":\"/b.epub\"}");
}

TEST(OtherFirmwareFiles, PowerLostWhileKeepingLeavesCrossInkFilesAlone) {
  Storage.files.clear();
  const std::string account = "{\"token_obf\":\"" + std::string(700, 'x') + "\"}";
  const std::vector<uint8_t> whole(account.begin(), account.end());
  Storage.files["/.crosspoint/koreader.json"] = whole;
  Storage.files["/.crosspoint/wifi.json"] = whole;
  // The copy of the first file was cut short; the others were never made.
  Storage.files["/.crosspoint/kept/koreader.json"] = std::vector<uint8_t>(whole.begin(), whole.begin() + 256);
  other_firmware::restoreSharedFiles();
  EXPECT_EQ(Storage.files["/.crosspoint/koreader.json"], whole);
  EXPECT_EQ(Storage.files["/.crosspoint/wifi.json"], whole);
  EXPECT_FALSE(Storage.exists("/.crosspoint/kept"));
}

TEST(OtherFirmwareInfo, ParsesStamp) {
  char tag[24];
  char sha[65];
  const std::string sum(64, 'a');
  const auto parse = [&](const std::string& text) {
    return other_firmware::parseStamp(text.data(), text.size(), tag, sizeof(tag), sha, sizeof(sha));
  };
  EXPECT_TRUE(parse("v1.8.4\n" + sum + "\n"));
  EXPECT_STREQ(tag, "v1.8.4");
  EXPECT_EQ(sum, sha);
  EXPECT_FALSE(parse(""));
  EXPECT_FALSE(parse("v1.8.4"));
  EXPECT_FALSE(parse("\n" + sum + "\n"));
  EXPECT_FALSE(parse("v1\n" + std::string(63, 'a') + "\n"));
  EXPECT_FALSE(parse("v1\n" + std::string(63, 'a') + "g\n"));
  EXPECT_FALSE(parse(std::string(24, 'v') + "\n" + sum + "\n"));
}

// CATALOG_FIRMWARE="path=sha256 path=sha256": the real releases the list
// offers, held to the checksums their own releases give.
TEST_F(OtherFirmware, RealCatalogImages) {
  const char* list = std::getenv("CATALOG_FIRMWARE");
  if (!list || !*list) GTEST_SKIP() << "set CATALOG_FIRMWARE to check the real releases";
  std::istringstream entries(list);
  std::string entry;
  while (entries >> entry) {
    const size_t eq = entry.rfind('=');
    std::ifstream in(entry.substr(0, eq), std::ios::binary);
    std::vector<uint8_t> image((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    ASSERT_GT(image.size(), 1000000u) << entry;
    Storage.files["/firmware/real.bin"] = image;
    EXPECT_EQ(other_firmware::verifyDownload("/firmware/real.bin", entry.substr(eq + 1).c_str()),
              firmware_flash::Result::OK)
        << entry;
    bool flashed = false;
    bool withShim = false;
    ASSERT_EQ(other_firmware::prepareSpare("/firmware/real.bin", nullptr, nullptr, &flashed, &withShim),
              firmware_flash::Result::OK)
        << entry;
    EXPECT_TRUE(withShim) << entry;
    const auto installed = parseImage(flash1);
    EXPECT_TRUE(installed.ok) << entry << " " << installed.why;
    other_firmware::AppInfo spare, file;
    EXPECT_TRUE(other_firmware::readSpareInfo(spare) && other_firmware::readFileInfo("/firmware/real.bin", file) &&
                spare.sameBuild(file))
        << entry;
    printf("%s: %zu bytes, %zu installed\n", entry.c_str(), image.size(), installed.size);
  }
}

TEST_F(OtherFirmware, RealEenkImage) {
  const char* path = std::getenv("EENK_FIRMWARE");
  if (!path || !*path) GTEST_SKIP() << "EENK_FIRMWARE not set";
  std::ifstream in(path, std::ios::binary);
  ASSERT_TRUE(in) << path;
  std::vector<uint8_t> eenk((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  ASSERT_GT(eenk.size(), 64u * 1024);
  ASSERT_LE(eenk.size(), kSlotSize);
  Storage.files["/eenk.bin"] = eenk;

  other_firmware::AppInfo info;
  ASSERT_TRUE(other_firmware::parseAppInfo(eenk.data(), eenk.size(), info));
  std::printf("eenk image: %zu bytes, name=%s version=%s\n", eenk.size(), info.name, info.version);
  EXPECT_STREQ(info.name, "eenk");

  bool flashed = false, withShim = false;
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, &flashed, &withShim),
            firmware_flash::Result::OK);
  EXPECT_TRUE(flashed);
  ASSERT_TRUE(withShim) << "eenk should take the return shim";
  const ParsedImage before = parseImage(eenk);
  const ParsedImage after = parseImage(flash1);
  ASSERT_TRUE(before.ok) << before.why;
  ASSERT_TRUE(after.ok) << after.why;
  ASSERT_EQ(after.segments.size(), before.segments.size() + 1);
  for (size_t i = 0; i < before.segments.size(); ++i) EXPECT_EQ(after.segments[i], before.segments[i]) << i;
  EXPECT_EQ(after.entry, after.segments.back().first);
  EXPECT_EQ(luiAddiValue(after.segments.back().second, return_shim::kEntryPatchOffset), before.entry);
  std::printf("eenk: %zu segments, entry 0x%08x, shim at 0x%08x, copy %zu bytes\n", before.segments.size(),
              before.entry, after.entry, after.size);
  EXPECT_EQ(Storage.files["/eenk.bin"], eenk);
  EXPECT_EQ(bootSelection(), &app0);
  ASSERT_TRUE(other_firmware::selectSpareForNextBoot(true));
  EXPECT_EQ(bootSelection(), &app1);
}
}  // namespace
