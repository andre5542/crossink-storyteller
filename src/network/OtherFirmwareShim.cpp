#include "OtherFirmwareShim.h"

#include <algorithm>
#include <cstring>

namespace other_firmware_shim {

namespace {
constexpr uint8_t kImageMagic = 0xE9;
constexpr uint16_t kChipC3 = 5;
constexpr size_t kHeaderSize = 24;
constexpr size_t kSegHeaderSize = 8;
constexpr uint8_t kMaxSegments = 16;
constexpr uint32_t kIramStart = 0x40380000u;
constexpr uint32_t kIramEnd = 0x403E0000u;
constexpr uint32_t kDramStart = 0x3FC80000u;
constexpr uint32_t kDramEnd = 0x3FCE0000u;
constexpr uint32_t kIramDramOffset = 0x700000u;

uint32_t le32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, sizeof(v));
  return v;
}

void put32(uint8_t* p, uint32_t v) { std::memcpy(p, &v, sizeof(v)); }

size_t padLength(size_t end) { return 16 - end % 16; }
}  // namespace

Plan plan(ReadAt read, void* ctx, size_t fileSize, size_t slotSize, const uint8_t* shim, size_t shimSize) {
  Plan p;
  uint8_t header[kHeaderSize];
  if (!read(ctx, 0, header, sizeof(header)) || header[0] != kImageMagic) {
    p.reason = "not an app image";
    return p;
  }
  uint16_t chip;
  std::memcpy(&chip, header + 12, sizeof(chip));
  if (chip != kChipC3) {
    p.reason = "not an ESP32-C3 image";
    return p;
  }
  p.segmentCount = header[1];
  p.hashAppended = header[23] != 0;
  p.originalEntry = le32(header + 4);
  if (p.segmentCount == 0 || p.segmentCount >= kMaxSegments) {
    p.reason = "no room for another segment";
    return p;
  }
  if (shimSize == 0 || shimSize % 4 != 0) {
    p.reason = "bad shim";
    return p;
  }

  size_t pos = kHeaderSize;
  uint32_t ramEnd = 0;
  for (uint8_t i = 0; i < p.segmentCount; ++i) {
    uint8_t seg[kSegHeaderSize];
    if (pos > fileSize || fileSize - pos < kSegHeaderSize || !read(ctx, pos, seg, sizeof(seg))) {
      p.reason = "segment table unreadable";
      return p;
    }
    const uint32_t addr = le32(seg);
    const uint32_t len = le32(seg + 4);
    pos += kSegHeaderSize;
    if (len > fileSize - pos) {
      p.reason = "segment runs past the end";
      return p;
    }
    uint32_t iram = 0;
    if (addr >= kIramStart && addr < kIramEnd) iram = addr;
    if (addr >= kDramStart && addr < kDramEnd) iram = addr + kIramDramOffset;
    if (iram != 0) ramEnd = std::max(ramEnd, iram + len);
    pos += len;
  }
  if (ramEnd == 0) {
    p.reason = "no RAM segment";
    return p;
  }
  p.bodyEnd = pos;
  p.shimAddress = (ramEnd + 15u) & ~15u;
  if (p.shimAddress + shimSize > kShimLimit) {
    p.reason = "no free RAM below the bootloader";
    return p;
  }

  // Original checksum byte, then fold in the shim's bytes (segment data only).
  const size_t oldPadEnd = pos + padLength(pos);
  uint8_t stored;
  if (oldPadEnd > fileSize || !read(ctx, oldPadEnd - 1, &stored, 1)) {
    p.reason = "checksum unreadable";
    return p;
  }
  uint8_t checksum = stored;
  for (size_t i = 0; i < shimSize; ++i) checksum ^= shim[i];
  p.checksum = checksum;

  const size_t shimEnd = pos + kSegHeaderSize + shimSize;
  p.patchedSize = shimEnd + padLength(shimEnd) + (p.hashAppended ? 32 : 0);
  if (p.patchedSize > slotSize) {
    p.reason = "too large for the slot with the shim";
    return p;
  }
  p.ok = true;
  return p;
}

bool patchWord(uint8_t* code, size_t size, size_t offset, uint32_t value) {
  if (offset + 8 > size) return false;
  uint32_t lui = le32(code + offset);
  uint32_t addi = le32(code + offset + 4);
  if ((lui & 0x7F) != 0x37 || (addi & 0x707F) != 0x13) return false;
  // addi sign-extends its 12-bit immediate, so round the upper part.
  const uint32_t hi = (value + 0x800u) >> 12;
  const uint32_t lo = value & 0xFFFu;
  lui = (lui & 0xFFFu) | (hi << 12);
  addi = (addi & 0x000FFFFFu) | (lo << 20);
  put32(code + offset, lui);
  put32(code + offset + 4, addi);
  return true;
}

bool PatchedImage::begin(ReadAt read, void* ctx, const Plan& plan, const uint8_t* shim, size_t shimSize) {
  if (!plan.ok || !read || !shim) return false;
  read_ = read;
  ctx_ = ctx;
  plan_ = plan;
  shim_ = shim;
  shimSize_ = shimSize;
  pos_ = 0;
  failed_ = false;
  if (!read(ctx, 0, header_, sizeof(header_))) return false;
  header_[1] = static_cast<uint8_t>(plan.segmentCount + 1);
  put32(header_ + 4, plan.shimAddress);
  mbedtls_sha256_free(&sha_);
  mbedtls_sha256_init(&sha_);
  return mbedtls_sha256_starts(&sha_, 0) == 0;
}

int PatchedImage::read(uint8_t* dst, size_t len) {
  if (failed_) return -1;
  const size_t trailerStart = plan_.patchedSize - (plan_.hashAppended ? 32 : 0);
  size_t done = 0;
  while (done < len && pos_ < plan_.patchedSize) {
    if (pos_ < trailerStart) {
      const size_t shimHeaderAt = plan_.bodyEnd;
      size_t count = 0;
      if (pos_ < kHeaderSize) {
        count = std::min(len - done, kHeaderSize - pos_);
        std::memcpy(dst + done, header_ + pos_, count);
      } else if (pos_ < shimHeaderAt) {
        // Original body: straight from the file, in one read.
        count = std::min(len - done, shimHeaderAt - pos_);
        if (!read_(ctx_, pos_, dst + done, count)) {
          failed_ = true;
          return -1;
        }
      } else {
        count = std::min(len - done, trailerStart - pos_);
        for (size_t i = 0; i < count; ++i) {
          if (!byteAt(pos_ + i, dst + done + i)) {
            failed_ = true;
            return -1;
          }
        }
      }
      if (mbedtls_sha256_update(&sha_, dst + done, count) != 0) {
        failed_ = true;
        return -1;
      }
      pos_ += count;
      done += count;
      if (pos_ == trailerStart && plan_.hashAppended && mbedtls_sha256_finish(&sha_, digest_) != 0) {
        failed_ = true;
        return -1;
      }
    } else {
      const size_t count = std::min(len - done, plan_.patchedSize - pos_);
      std::memcpy(dst + done, digest_ + (pos_ - trailerStart), count);
      pos_ += count;
      done += count;
    }
  }
  return static_cast<int>(done);
}

bool PatchedImage::byteAt(size_t pos, uint8_t* out) {
  const size_t segHeader = plan_.bodyEnd;
  const size_t shimStart = segHeader + kSegHeaderSize;
  const size_t shimEnd = shimStart + shimSize_;
  const size_t padEnd = shimEnd + padLength(shimEnd);
  if (pos < shimStart) {
    uint8_t seg[kSegHeaderSize];
    put32(seg, plan_.shimAddress);
    put32(seg + 4, static_cast<uint32_t>(shimSize_));
    *out = seg[pos - segHeader];
  } else if (pos < shimEnd) {
    *out = shim_[pos - shimStart];
  } else if (pos < padEnd) {
    *out = pos == padEnd - 1 ? plan_.checksum : 0;
  } else {
    return false;
  }
  return true;
}

}  // namespace other_firmware_shim
