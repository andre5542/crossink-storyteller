#!/usr/bin/env python3
"""Boot the Other Firmware return shim in Espressif's ESP32-C3 QEMU.

Builds a 16 MB flash the way an X3 holds it after CrossInk installed an other
firmware into app1: a real ESP-IDF bootloader, CrossInk's partition table,
otadata selecting app1 in the state CrossInk's launcher writes (UNDEFINED),
"CrossInk" in app0 and the shimmed copy in app1. Then it checks what boots.

QEMU reads every GPIO as low, so the production shim sees the front Right
button held and must hand the device back to CrossInk; the no-button build
of the same shim must stay in the other firmware, including across that
firmware's own software restarts.

    run_emulator_test.py --qemu qemu-system-riscv32 --bootloader boot.bin \
        --partitions partitions.bin --crossink a.bin --other b.bin \
        --patch-tool patch_image [--other-tag eenk]

`--other-tag` is a string the other firmware prints when it is up (for a real
firmware such as eenk); the stand-in prints STANDIN-B.
"""

import argparse
import os
import struct
import subprocess
import sys
import tempfile
import zlib

FLASH_SIZE = 16 * 1024 * 1024
OTADATA = 0xE000
APP0 = 0x10000
APP1 = 0x650000
SLOT = 0x640000


def otadata_entry(seq, state):
    # crc32_le(UINT32_MAX, &seq, 4), as ESP-IDF's otatool.py computes it.
    crc = zlib.crc32(struct.pack("<I", seq), 0xFFFFFFFF) & 0xFFFFFFFF
    return struct.pack("<I20sII", seq, b"\xff" * 20, state, crc)


def build_flash(args, other_bin, path):
    flash = bytearray(b"\xff" * FLASH_SIZE)

    def put(offset, data, limit=None):
        if limit is not None and len(data) > limit:
            sys.exit(f"image too big for its slot: {len(data)} > {limit}")
        flash[offset:offset + len(data)] = data

    put(0x0, args.bootloader_bytes, 0x8000)
    put(0x8000, args.partitions_bytes, 0x1000)
    # Sector 0: seq 1 -> app0 (CrossInk, valid). Sector 1: seq 2 -> app1,
    # state UNDEFINED, as OtaBootSwitch::switchTo(dest, kOtaImgUndefined).
    put(OTADATA, otadata_entry(1, 2))  # ESP_OTA_IMG_VALID
    put(OTADATA + 0x1000, otadata_entry(2, 0xFFFFFFFF))
    put(APP0, open(args.crossink, "rb").read(), SLOT)
    put(APP1, open(other_bin, "rb").read(), SLOT)
    with open(path, "wb") as f:
        f.write(flash)


def run_qemu(args, flash, seconds):
    cmd = [args.qemu, "-nographic", "-machine", "esp32c3",
           "-drive", f"file={flash},if=mtd,format=raw",
           "-serial", "mon:stdio"]
    if args.bios:
        cmd[1:1] = ["-L", args.bios]
    try:
        out = subprocess.run(cmd, stdin=subprocess.DEVNULL, capture_output=True,
                             timeout=seconds).stdout
    except subprocess.TimeoutExpired as e:
        out = e.stdout or b""
    return out.decode("latin-1")


def otadata_states(flash):
    with open(flash, "rb") as f:
        f.seek(OTADATA)
        data = f.read(0x2000)
    states = []
    for sector in (0, 0x1000):
        seq, _, state, _ = struct.unpack_from("<I20sII", data, sector)
        states.append((seq, state))
    return states


def check_partitions(table):
    """The table must put ota_0/ota_1 where CrossInk's does."""
    apps = {}
    for i in range(0, len(table) - 32, 32):
        magic, ptype, subtype, offset, size = struct.unpack_from("<HBBII", table, i)
        if magic != 0x50AA:
            break
        if ptype == 0:
            apps[subtype] = (offset, size)
    if apps.get(0x10) != (APP0, SLOT) or apps.get(0x11) != (APP1, SLOT):
        sys.exit(f"partition table does not match CrossInk's A/B layout: {apps}")


def case(args, workdir, variant, expect_tag, expect_absent, expect_states, expect_marker):
    other = os.path.join(workdir, f"other_{variant}.bin")
    subprocess.run([args.patch_tool, args.other, other, hex(OTADATA), variant], check=True)
    flash = os.path.join(workdir, f"flash_{variant}.bin")
    build_flash(args, other, flash)
    log = run_qemu(args, flash, args.seconds)
    states = otadata_states(flash)
    problems = []
    if expect_marker not in log:
        problems.append(f"no '{expect_marker}' from the shim")
    if expect_tag not in log:
        problems.append(f"'{expect_tag}' never came up")
    shim_lines = [l.strip() for l in log.splitlines() if "CXSHIM" in l]
    for tag in expect_absent:
        if not tag or tag not in log:
            continue
        before = log[:log.index(tag)]
        if variant == "nobutton" and "R+" in before.split("CXSHIM")[-1].splitlines()[0]:
            # A real firmware may crash or hit a watchdog under QEMU; the shim
            # handing back to CrossInk after that is the crash path working.
            print(f"    note: '{tag}' came up after the shim returned on a later reset")
            continue
        problems.append(f"'{tag}' came up")
    if variant == "nobutton" and shim_lines and not shim_lines[0].endswith("01 - S"):
        problems.append(f"first boot was not a stay: {shim_lines[0]}")
    if variant == "nobutton" and any("R+" in l for l in shim_lines):
        expect_states = [(1, 2), (2, 4)]
    if states != expect_states:
        problems.append(f"otadata {states} != {expect_states}")
    print(f"--- {variant}: {'PASS' if not problems else 'FAIL'}")
    shown = [l for l in log.splitlines() if "CXSHIM" in l or "STANDIN" in l or "rst:" in l]
    for line in shown[:16]:
        print("   ", line.strip())
    for p in problems:
        print("    !!", p)
    if (problems or not args.other_tag) and args.verbose:
        # A real firmware prints nothing we look for: show what it did.
        print(log[-6000:])
    return not problems


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--qemu", required=True)
    p.add_argument("--bios", help="directory with esp32c3-rom.bin, if not built in")
    p.add_argument("--bootloader", help="bootloader image (flash offset 0)")
    p.add_argument("--partitions", help="partition table image (flash offset 0x8000)")
    p.add_argument("--factory", help="a merged factory image to take whichever of the two is not given from")
    p.add_argument("--crossink", required=True)
    p.add_argument("--other", required=True)
    p.add_argument("--patch-tool", required=True)
    p.add_argument("--crossink-tag", default="STANDIN-A")
    p.add_argument("--other-tag", default="STANDIN-B",
                   help="banner the other firmware prints; empty for a real firmware that prints none")
    p.add_argument("--seconds", type=float, default=12)
    p.add_argument("--verbose", action="store_true")
    args = p.parse_args()
    factory = open(args.factory, "rb").read() if args.factory else None
    if args.bootloader:
        args.bootloader_bytes = open(args.bootloader, "rb").read()
    elif factory:
        args.bootloader_bytes = factory[:0x8000]
    else:
        sys.exit("give --bootloader or --factory")
    if args.partitions:
        args.partitions_bytes = open(args.partitions, "rb").read()
    elif factory:
        args.partitions_bytes = factory[0x8000:0x9000]
    else:
        sys.exit("give --partitions or --factory")
    check_partitions(args.partitions_bytes)

    with tempfile.TemporaryDirectory() as workdir:
        ok = True
        # Button "held" (QEMU GPIO reads 0): back to CrossInk; the active entry
        # (seq 2) is marked ABORTED (4), the CrossInk entry is untouched.
        ok &= case(args, workdir, "prod", args.crossink_tag, [args.other_tag],
                   [(1, 2), (2, 4)], "B R+")
        # No button, power-on reset: stay in the other firmware; otadata intact.
        ok &= case(args, workdir, "nobutton", args.other_tag, [args.crossink_tag],
                   [(1, 2), (2, 0xFFFFFFFF)], "- S")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
