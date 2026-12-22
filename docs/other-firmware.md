# Other Firmware

`Settings > System > Other Firmware` runs a second firmware (for example
[eenk](https://github.com/t0mg/eenk), an interactive story player for the
X3/X4) without removing CrossInk.

## How it works

The X3/X4 flash has two app slots of 6,553,600 bytes each
(`partitions.csv`: `app0`, `app1`). CrossInk runs from one. The other is the
spare slot, which `Check for Updates` and `SD Card Firmware Update` write the
next CrossInk into.

- **Choose** picks a `.bin` file on the SD card and remembers its path in
  `/.crosspoint/other-firmware.txt`.
- **Start** validates the file (chip, segment table, checksum, SHA-256 and
  board tag, as for an SD update), compares it with the spare slot and writes
  it only when they differ, then points the boot record at the spare slot and
  restarts. Copying never changes which slot boots; only the final step does.
- **After an update**: an online or SD update puts the new CrossInk in the
  spare slot, replacing the other firmware. `Check for Updates` says so, and the
  next **Start** copies it back from the SD card.

Code: `src/network/OtherFirmware*.cpp`, `firmware_flash::prepareSpareFromSdPath`
in `src/network/FirmwareFlasher.cpp`, and
`src/activities/settings/OtherFirmwareActivity.cpp`.

## Coming back to CrossInk

CrossInk is not running while the other firmware is, so on the ESP32-C3
(X3/X4) the copy it installs carries a small boot shim that decides, on every
start of the other firmware, whether to hand the reader back:

| Start | Stays in the other firmware | Back to CrossInk |
| --- | --- | --- |
| Power on, wake from deep sleep | yes | |
| The other firmware restarting itself (eenk does this to open a story) | yes | |
| Front **Right** button held while the reader starts | | yes |
| Crash or watchdog reset in the other firmware | | yes |

So from eenk's power-off sleep: hold **Right**, then press the power button.
A firmware that crashes at start cannot keep the reader either. The other
firmware's own switch still works (eenk: `Options > Switch Firmware`).

How the shim works (`tools/return-shim`, `src/network/OtherFirmwareShim.cpp`):

- **The SD file is never changed.** The copy in the spare slot is that file with
  one extra RAM segment (about 800 bytes of code), the header's entry point moved
  to it, and the checksum and SHA-256 recomputed. Every original segment keeps
  its bytes and address, so the app descriptor, flash-mapped code and version
  shown in the menu are the original's. After its decision the shim jumps to the
  original entry point.
- **Going back** clears bits of the other firmware's boot record entry (state
  `UNDEFINED` to `ABORTED`), with no erase, reads it back, and restarts. Every
  ESP-IDF bootloader since rollback support skips an `ABORTED` entry and boots
  the other valid one, which is CrossInk's. CrossInk writes the entry with state
  `UNDEFINED` when the copy has the shim, and `NEW` when it does not.
- **What it reads**: the chip's reset reason, ESP-IDF's reset hint in
  `RTC_CNTL_STORE6` (panic and task/interrupt watchdogs show there as a software
  reset), and `GPIO1`, which the Right button pulls to ground on the X3/X4
  button ladder. Decision code: `tools/return-shim/return_policy.h`.
- **When it is left out**: a non-C3 image, or one with no RAM segment or no room
  for one more segment. The copy is then installed unchanged, as before, and the
  way back is the other firmware's own switch.
- `tools/return-shim/build.py` compiles `shim.c` into
  `src/network/ReturnShimBlob.h` (RISC-V GCC, no data sections, two
  placeholders for the original entry point and the otadata address, filled at
  install). CI checks the header still matches the source.

**A firmware you write** can also switch back itself: point the boot record
back at CrossInk's slot as the first thing it does after starting
(`src/network/OtaBootSwitch.cpp`, about 80 lines, MIT:
`ota_boot::switchTo(esp_ota_get_next_update_partition(nullptr))` early in
`setup()`).

## Risks

- **The previous CrossInk is gone.** The spare slot normally keeps the last
  CrossInk version. Installing another firmware replaces it.
- **Without the shim** (non-C3 boards, unusual images), a firmware that never
  switches back keeps the reader in it until you reflash CrossInk: over USB
  (unlocked readers), or from that firmware's own SD updater if it has one
  (eenk does).
- **The shim is tested in an emulator, not yet on a reader.** What only a real
  X3 can confirm: that its factory bootloader skips the `ABORTED` entry like
  the ESP-IDF 4.4 bootloader tested (ESP-IDF's code has done so since 4.x), that `GPIO1` reads low with Right
  held at power-on, and that a wake from eenk's deep sleep stays in eenk.
- **Its own updater writes CrossInk's slot.** eenk's `Firmware Update` flashes
  into the other slot, which is CrossInk's while eenk runs. Flashing the wrong
  file there removes CrossInk until reflashed.
- **Shared flash areas.** On the X3/X4, eenk keeps its current story in the
  `spiffs` partition, where CrossInk keeps downloaded languages and
  hyphenation. Expect to reinstall those after an eenk session. Both firmwares
  also share NVS.

## Tests

- `test/other_firmware`: the device code (`OtherFirmwareDevice.cpp`, the real
  flasher and boot switch) on a RAM flash with the X3/X4 layout: copy without
  switching, no write when the slot matches, start selects the spare slot,
  an OTA update replaces it and the next start copies it back, bad images leave
  the slot alone. With `EENK_FIRMWARE=/path/to/x3x4-firmware.bin` it also runs
  on a real eenk release; CI downloads the latest one. It also checks the
  shimmed copy (original segments unchanged, entry moved, checksum and SHA
  valid, no rewrite when it already matches), the `UNDEFINED` to `ABORTED`
  hand-back, and the return decision for every reset reason.
- `test/other_firmware/emulator`: Espressif's ESP32-C3 QEMU booting a 16 MB
  flash with a real ESP-IDF bootloader, CrossInk's partition table and otadata
  as CrossInk writes it. A stand-in "CrossInk" in `app0`, the shimmed copy in
  `app1`. QEMU reads every GPIO as low, so the production shim sees Right held
  and must go back to CrossInk (otadata entry becomes `ABORTED`); a build of the
  shim with no button must stay, including across the other firmware's own
  restarts. CI runs it behind an ESP-IDF 4.4 bootloader on stand-ins and on
  the real eenk release: with Right "held" eenk hands straight back; without,
  eenk starts, crashes on the missing display hardware (interrupt watchdog)
  and the shim hands back on the next reset. eenk's own ESP-IDF 5.x
  bootloader stops in QEMU before loading any app, shim or not, so that run
  is report only.
  Locally: `test/other_firmware/emulator/build.sh /tmp/emu`, then
  `run_emulator_test.py --help`.
- `tools/regression/scenarios/other-firmware.scn` and
  `other-firmware-ota-note.scn`: the screen in the simulator, where the spare
  slot is a file on the simulated SD card (`src/simulator/SimOtherFirmware.cpp`).
