#pragma once
// RAM-backed flash for test/other_firmware: the X3/X4 partitions.csv layout.
#include <cstddef>
#include <cstdint>
using esp_err_t = int;
constexpr esp_err_t ESP_OK = 0;
constexpr esp_err_t ESP_FAIL = -1;
constexpr uint8_t ESP_PARTITION_TYPE_APP = 0, ESP_PARTITION_TYPE_DATA = 1;
constexpr uint8_t ESP_PARTITION_SUBTYPE_DATA_OTA = 0, ESP_PARTITION_SUBTYPE_APP_OTA_0 = 0x10,
                  ESP_PARTITION_SUBTYPE_APP_OTA_1 = 0x11;
struct esp_partition_t {
  uint8_t type;
  uint8_t subtype;
  uint32_t address;
  uint32_t size;
  const char* label;
};
const esp_partition_t* esp_partition_find_first(uint8_t type, uint8_t subtype, const char* label);
esp_err_t esp_partition_read(const esp_partition_t*, size_t, void*, size_t);
esp_err_t esp_partition_erase_range(const esp_partition_t*, size_t, size_t);
esp_err_t esp_partition_write(const esp_partition_t*, size_t, const void*, size_t);
