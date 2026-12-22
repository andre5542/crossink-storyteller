#pragma once

#include <mbedtls/sha256.h>

#include <cstddef>
#include <cstdint>

// The boot shim CrossInk appends to the copy of an "Other firmware" it
// installs (tools/return-shim, docs/other-firmware.md).
//
// The installed copy is the SD file with three changes: one extra RAM segment
// holding the shim, the header's segment count and entry point, and the
// checksum and SHA-256 trailer recomputed. Every original segment keeps its
// bytes and its place, so flash-mapped code and the app descriptor are where
// the original build put them. The SD file itself is never changed.

namespace other_firmware_shim {

// Reads `len` bytes at `offset` of the original image; false on failure.
using ReadAt = bool (*)(void* ctx, size_t offset, uint8_t* dst, size_t len);

struct Plan {
  bool ok = false;
  const char* reason = "";   // why the image cannot take the shim (logs only)
  uint8_t segmentCount = 0;  // original
  bool hashAppended = false;
  uint32_t originalEntry = 0;
  uint32_t shimAddress = 0;  // IRAM load address of the shim segment
  size_t bodyEnd = 0;        // end of the last original segment
  uint8_t checksum = 0;      // new XOR checksum byte
  size_t patchedSize = 0;
};

// Lowest IRAM address after every RAM segment of the image, rounded up to 16.
// The shim must end below kShimLimit, well clear of where ESP-IDF bootloaders
// keep their own code and stack (0x403CC710 and up in IDF 5.x).
constexpr uint32_t kShimLimit = 0x403C0000u;

// Work out where the shim goes. `fileSize` is the validated original image's
// size. Needs an ESP32-C3 image with at least one IRAM/DRAM segment and room
// for one more segment.
Plan plan(ReadAt read, void* ctx, size_t fileSize, size_t slotSize, const uint8_t* shim, size_t shimSize);

// Fill the shim's two lui/addi placeholders (at the given byte offsets).
bool patchWord(uint8_t* code, size_t size, size_t offset, uint32_t value);

// Streams the installed copy: header, original body, shim segment, padding
// with checksum, SHA-256 trailer. Rewind with begin() for a second pass.
class PatchedImage {
 public:
  PatchedImage() { mbedtls_sha256_init(&sha_); }
  ~PatchedImage() { mbedtls_sha256_free(&sha_); }
  PatchedImage(const PatchedImage&) = delete;
  PatchedImage& operator=(const PatchedImage&) = delete;

  // `shim` must already be patched and outlive this object. Returns false
  // when the plan is not usable.
  bool begin(ReadAt read, void* ctx, const Plan& plan, const uint8_t* shim, size_t shimSize);
  // Next bytes of the image; returns the count (0 at the end, -1 on error).
  int read(uint8_t* dst, size_t len);
  size_t size() const { return plan_.patchedSize; }

 private:
  ReadAt read_ = nullptr;
  void* ctx_ = nullptr;
  Plan plan_;
  const uint8_t* shim_ = nullptr;
  size_t shimSize_ = 0;
  size_t pos_ = 0;
  uint8_t header_[24] = {};
  uint8_t digest_[32] = {};
  mbedtls_sha256_context sha_;
  bool failed_ = false;

  bool byteAt(size_t pos, uint8_t* out);  // pre-trailer bytes, one region at a time
};

}  // namespace other_firmware_shim
