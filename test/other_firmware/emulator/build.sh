#!/usr/bin/env bash
# Builds the emulator test's stand-in apps and the host install tool into $1.
# Needs riscv64-unknown-elf-gcc, esptool, g++ and OpenSSL headers.
set -euo pipefail
out=${1:?output directory}
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
mkdir -p "$out"
for tag in A B; do
  extra=()
  [ "$tag" = B ] && extra=(-DRESTARTS)
  riscv64-unknown-elf-gcc -march=rv32imc_zicsr -mabi=ilp32 -Os -ffreestanding -nostdlib -nostartfiles \
    -fno-pic -mcmodel=medany -msmall-data-limit=0 "-DTAG=\"$tag\"" "${extra[@]}" \
    -T "$here/standin.ld" -o "$out/standin_$tag.elf" "$here/standin.c"
  python3 -m esptool --chip esp32c3 elf2image --flash-mode dio --flash-freq 80m --flash-size 16MB \
    -o "$out/standin_$tag.bin" "$out/standin_$tag.elf" >/dev/null
done
g++ -std=c++17 -O1 -Wno-deprecated-declarations -I "$repo/src/network" -I "$repo/test/other_firmware" \
  -I "$repo/test/asset_download/stubs" "$here/patch_image.cpp" "$repo/src/network/OtherFirmwareShim.cpp" \
  -lcrypto -o "$out/patch_image"
echo "built into $out"
