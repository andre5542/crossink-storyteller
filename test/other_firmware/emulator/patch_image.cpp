// Host tool for the emulator test: writes the copy of an app image that
// CrossInk would install, using the real installer code (OtherFirmwareShim).
//   patch_image <in.bin> <out.bin> <otadata offset> <prod|nobutton>
#include <OtherFirmwareShim.h>
#include <ReturnShimBlob.h>
#include <ReturnShimNoButtonBlob.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

namespace {
std::vector<uint8_t> input;
bool readAt(void*, size_t offset, uint8_t* dst, size_t len) {
  if (offset > input.size() || input.size() - offset < len) return false;
  std::memcpy(dst, input.data() + offset, len);
  return true;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 5) {
    std::fprintf(stderr, "usage: %s in.bin out.bin otadata-offset prod|nobutton\n", argv[0]);
    return 2;
  }
  std::ifstream in(argv[1], std::ios::binary);
  input.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  const uint32_t otadata = static_cast<uint32_t>(std::strtoul(argv[3], nullptr, 0));
  const bool prod = std::strcmp(argv[4], "prod") == 0;
  std::vector<uint8_t> shim = prod ? std::vector<uint8_t>(return_shim::kCode, return_shim::kCode + return_shim::kSize)
                                   : std::vector<uint8_t>(return_shim_no_button::kCode,
                                                          return_shim_no_button::kCode + return_shim_no_button::kSize);
  const size_t entryAt = prod ? return_shim::kEntryPatchOffset : return_shim_no_button::kEntryPatchOffset;
  const size_t otadataAt = prod ? return_shim::kOtadataPatchOffset : return_shim_no_button::kOtadataPatchOffset;
  uint32_t entry;
  if (input.size() < 24) return 1;
  std::memcpy(&entry, input.data() + 4, 4);
  if (!other_firmware_shim::patchWord(shim.data(), shim.size(), entryAt, entry) ||
      !other_firmware_shim::patchWord(shim.data(), shim.size(), otadataAt, otadata)) {
    std::fprintf(stderr, "could not patch the shim\n");
    return 1;
  }
  const auto plan = other_firmware_shim::plan(readAt, nullptr, input.size(), 0x640000, shim.data(), shim.size());
  if (!plan.ok) {
    std::fprintf(stderr, "no plan: %s\n", plan.reason);
    return 1;
  }
  other_firmware_shim::PatchedImage image;
  if (!image.begin(readAt, nullptr, plan, shim.data(), shim.size())) return 1;
  std::vector<uint8_t> out(image.size());
  if (image.read(out.data(), out.size()) != static_cast<int>(out.size())) return 1;
  std::ofstream(argv[2], std::ios::binary).write(reinterpret_cast<const char*>(out.data()), out.size());
  std::printf("segments %u -> %u, entry 0x%08x -> shim 0x%08x, %zu -> %zu bytes\n", plan.segmentCount,
              plan.segmentCount + 1, plan.originalEntry, plan.shimAddress, input.size(), out.size());
  return 0;
}
