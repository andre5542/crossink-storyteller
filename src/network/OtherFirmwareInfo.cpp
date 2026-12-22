// Pure parsing for "Other firmware" (see OtherFirmware.h). Kept free of I/O so
// the native tests compile it as is.
//
// Descriptor layout follows ESP-IDF esp_app_format.h; the approach matches
// eenk's OtaSlotDesc.h (t0mg/eenk, MIT).

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "OtherFirmware.h"

namespace other_firmware {

namespace {
constexpr uint8_t kImageMagic = 0xE9;
constexpr uint32_t kAppDescMagic = 0xABCD5432u;
constexpr size_t kVersionOffset = 0x10;
constexpr size_t kProjectNameOffset = 0x30;
constexpr size_t kElfShaOffset = 0x90;

void copyPrintable(const uint8_t* src, size_t maxLen, char* dst, size_t dstSize) {
  size_t out = 0;
  for (size_t i = 0; i < maxLen && out + 1 < dstSize; ++i) {
    const uint8_t c = src[i];
    if (c == 0) break;
    if (c >= 0x20 && c < 0x7F) dst[out++] = static_cast<char>(c);
  }
  dst[out] = '\0';
}

bool shaPopulated(const uint8_t* sha) {
  bool allZero = true;
  bool allFf = true;
  for (size_t i = 0; i < 32; ++i) {
    if (sha[i] != 0x00) allZero = false;
    if (sha[i] != 0xFF) allFf = false;
  }
  return !allZero && !allFf;
}
}  // namespace

bool AppInfo::hasName() const { return valid && name[0] != '\0' && std::strcmp(name, "arduino-lib-builder") != 0; }

bool AppInfo::sameBuild(const AppInfo& other) const {
  return valid && other.valid && std::memcmp(elfSha256, other.elfSha256, sizeof(elfSha256)) == 0;
}

bool parseAppInfo(const uint8_t* buf, size_t len, AppInfo& out) {
  out = AppInfo{};
  if (!buf || len < kProbeBytes || buf[0] != kImageMagic) return false;
  const uint8_t* desc = buf + kAppDescOffset;
  uint32_t magic;
  std::memcpy(&magic, desc, sizeof(magic));  // little-endian on every target
  if (magic != kAppDescMagic) return false;
  const uint8_t* sha = desc + kElfShaOffset;
  if (!shaPopulated(sha)) return false;
  std::memcpy(out.elfSha256, sha, sizeof(out.elfSha256));
  copyPrintable(desc + kProjectNameOffset, 32, out.name, sizeof(out.name));
  copyPrintable(desc + kVersionOffset, 32, out.version, sizeof(out.version));
  out.valid = true;
  return true;
}

bool isSha256Text(const char* text) {
  if (!text || std::strlen(text) != 64) return false;
  for (const char* p = text; *p; ++p) {
    const bool hex = (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f') || (*p >= 'A' && *p <= 'F');
    if (!hex) return false;
  }
  return true;
}

bool parseStamp(const char* text, const size_t len, char* tag, const size_t tagSize, char* sha256,
                const size_t shaSize) {
  tag[0] = sha256[0] = '\0';
  const char* end = text + len;
  const char* eol = std::find(text, end, '\n');
  const size_t tagLen = static_cast<size_t>(eol - text);
  if (eol == end || tagLen == 0 || tagLen >= tagSize) return false;
  const char* sha = eol + 1;
  const char* shaEnd = std::find(sha, end, '\n');
  if (static_cast<size_t>(shaEnd - sha) != 64 || shaSize < 65) return false;
  std::memcpy(sha256, sha, 64);
  sha256[64] = '\0';
  if (!isSha256Text(sha256)) {
    sha256[0] = '\0';
    return false;
  }
  std::memcpy(tag, text, tagLen);
  tag[tagLen] = '\0';
  return true;
}

bool digestMatches(const uint8_t digest[32], const char* hex) {
  if (!isSha256Text(hex)) return false;
  const auto nibble = [](const char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c - 'A' + 10;
  };
  for (size_t i = 0; i < 32; ++i) {
    if (digest[i] != ((nibble(hex[i * 2]) << 4) | nibble(hex[i * 2 + 1]))) return false;
  }
  return true;
}

void formatLabel(const AppInfo& info, const char* path, char* out, size_t outSize) {
  if (outSize == 0) return;
  if (info.hasName()) {
    if (info.version[0] != '\0') {
      snprintf(out, outSize, "%s %s", info.name, info.version);
    } else {
      snprintf(out, outSize, "%s", info.name);
    }
    return;
  }
  const char* base = path ? std::strrchr(path, '/') : nullptr;
  base = base ? base + 1 : (path ? path : "");
  snprintf(out, outSize, "%s", base);
}

}  // namespace other_firmware
