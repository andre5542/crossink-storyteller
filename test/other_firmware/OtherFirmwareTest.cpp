// "Other firmware" on a RAM flash laid out like the X3/X4 (partitions.csv):
// copy an image into the spare slot without touching the boot record, skip the
// copy when the slot already matches, select the spare slot for one start, and
// copy again after an OTA update has put CrossInk in that slot.
#include <FirmwareFlasher.h>
#include <HalStorage.h>
#include <OtaBootSwitch.h>
#include <OtherFirmware.h>
#include <esp_ota_ops.h>
#include <gtest/gtest.h>
#include <openssl/sha.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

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
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, &flashed), firmware_flash::Result::OK);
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
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, &flashed), firmware_flash::Result::OK);
  erases = writes = 0;
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, &flashed), firmware_flash::Result::OK);
  EXPECT_FALSE(flashed);
  EXPECT_EQ(erases, 0u);
  EXPECT_EQ(writes, 0u);
}

TEST_F(OtherFirmware, SelectBootsSpareOnceStateNew) {
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, nullptr), firmware_flash::Result::OK);
  ASSERT_TRUE(other_firmware::selectSpareForNextBoot());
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
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, nullptr), firmware_flash::Result::OK);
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
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, &flashed), firmware_flash::Result::OK);
  EXPECT_TRUE(flashed);
  EXPECT_TRUE(slotStartsWith(flash0, other));
  EXPECT_EQ(bootSelection(), &app1) << "copying back must not select it";
  ASSERT_TRUE(other_firmware::selectSpareForNextBoot());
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
  EXPECT_NE(other_firmware::prepareSpare("/broken.bin", nullptr, nullptr, nullptr), firmware_flash::Result::OK);
  EXPECT_EQ(other_firmware::prepareSpare("/s3.bin", nullptr, nullptr, nullptr), firmware_flash::Result::BAD_CHIP);
  EXPECT_EQ(other_firmware::prepareSpare("/missing.bin", nullptr, nullptr, nullptr), firmware_flash::Result::OPEN_FAIL);
  EXPECT_EQ(flash1, before);
  EXPECT_EQ(bootSelection(), &app0);
}

TEST_F(OtherFirmware, RefusesWhenBootRecordIsNotOnRunningSlot) {
  ASSERT_TRUE(ota_boot::switchTo(&app1));  // a switch already pending
  EXPECT_FALSE(other_firmware::spareSlotAvailable());
  EXPECT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, nullptr), firmware_flash::Result::NO_PARTITION);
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

  bool flashed = false;
  ASSERT_EQ(other_firmware::prepareSpare("/eenk.bin", nullptr, nullptr, &flashed), firmware_flash::Result::OK);
  EXPECT_TRUE(flashed);
  EXPECT_TRUE(slotStartsWith(flash1, eenk));
  EXPECT_EQ(bootSelection(), &app0);
  ASSERT_TRUE(other_firmware::selectSpareForNextBoot());
  EXPECT_EQ(bootSelection(), &app1);
}
}  // namespace
