# How Other Firmware works

This page explains the code behind [Other Firmware](../other-firmware.md).

## The two slots

The X3 and X4 have two app slots of 6,553,600 bytes each, `app0` and `app1` in `partitions.csv`. CrossInk runs from one. The other is the spare slot, where `Check for Updates` and `SD Card Firmware Update` write the next CrossInk.

1. `Start` validates the file: the chip, the segment table, the checksum, the SHA-256, and the board tag.
2. It compares the file with the spare slot and writes it only if they are different. This does not change which slot starts.
3. It points the boot record at the spare slot and restarts.

`/.crosspoint/other-firmware.txt` keeps the path of the file. `/.crosspoint/kept` keeps the copies of the five files that the other firmware can change: the sync account, the Wi-Fi networks, the OPDS servers, the recent books, and the current state. The next start of CrossInk restores them before it reads them.

The code is in `src/network/OtherFirmware*.cpp`, `firmware_flash::prepareSpareFromSdPath` in `src/network/FirmwareFlasher.cpp`, and `src/activities/settings/OtherFirmwareActivity.cpp`.

## Downloads

`src/network/OtherFirmwareCatalog.cpp` has the list. The reader reads the latest release of each project from GitHub, over a connection whose certificate it verifies.

- It refuses a release that has no size or no SHA-256, or that does not fit in the slot with the return shim.
- The file must match the SHA-256, be a good ESP32-C3 image, and be able to take the return shim. Only then does it replace an older copy.
- If the connection drops, the download continues where it stopped. After three tries in a row without a byte, the reader offers `Retry`.
- A download first restarts the reader with only the network, as `Check for Updates` does, because Settings leaves too little memory for a verified connection.

TRMNL is not in the list. It erases the memory where CrossInk keeps downloaded languages, and its updates overwrite CrossInk.

## The return shim

CrossInk does not run while the other firmware does, so the copy in the spare slot gets a small program, the return shim. It runs at each start and decides which firmware continues.

| Start | Result |
|---|---|
| Power on, or wake from deep sleep | The other firmware |
| The other firmware restarts itself, as eenk does to open a story | The other firmware |
| The front Right button is held | CrossInk |
| A crash or a watchdog reset | CrossInk |

- The SD file never changes. The copy in the slot has one more RAM segment of about 800 bytes, a new entry point, and a new checksum and SHA-256. All the original segments keep their bytes and addresses.
- To go back, the shim changes the other firmware's entry in the boot record from `UNDEFINED` to `ABORTED`, reads it back, and restarts. It erases nothing. An ESP-IDF bootloader with rollback support then skips that entry and starts CrossInk.
- It reads the reset reason, ESP-IDF's reset hint in `RTC_CNTL_STORE6`, and `GPIO1`, which the Right button pulls to ground. The hint shows the crashes and watchdog resets that look like a software reset. `tools/return-shim/return_policy.h` has the decision.
- An image that is not for the C3, that has no RAM segment, or that has no room for one more gets no shim. CrossInk installs it unchanged and writes its boot entry as `NEW` and not `UNDEFINED`.
- `tools/return-shim/build.py` compiles `shim.c` into `src/network/ReturnShimBlob.h`. CI makes sure that the header matches the source.

If you write a firmware, it can also switch back by itself. Early in `setup()`, call `ota_boot::switchTo(esp_ota_get_next_update_partition(nullptr))`. The function is in `src/network/OtaBootSwitch.cpp`, which has the MIT license.

## What only a real X3 can show

- Its factory bootloader skips an `ABORTED` entry, as the ESP-IDF 4.4 bootloader in the test does.
- `GPIO1` is low when Right is held at power-on.
- A wake from eenk's deep sleep stays in eenk.

## Tests

- `test/other_firmware` runs the device code on a RAM copy of the flash. It covers the copy, the boot record, bad images, the shim, and each reset reason. With `EENK_FIRMWARE` and `CATALOG_FIRMWARE`, it also uses the real releases, which CI downloads.
- `test/other_firmware/emulator` starts a 16 MB flash in Espressif's ESP32-C3 QEMU, with an ESP-IDF 4.4 bootloader. QEMU reads every GPIO as low, so the normal shim must go back to CrossInk, and a build without the button must stay. The real eenk crashes there because it has no display, and the shim then goes back. eenk's own ESP-IDF 5.x bootloader stops in QEMU before it loads an app, so CI only reports that run. To run it, use `build.sh /tmp/emu`, then `run_emulator_test.py --help`.
- `tools/regression/scenarios/other-firmware*.scn` covers the screens in the simulator: a download that is cut twice, an update, a cancel, and each refusal. There, the spare slot is a file on the simulated card (`src/simulator/SimOtherFirmware.cpp`).
