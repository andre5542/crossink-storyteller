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

CrossInk is not running while the other firmware is, so the way back belongs
to the other firmware:

- **eenk**: `Options > Switch Firmware`, or the story menu. It switches to the
  other slot in about a second.
- **A firmware you write**: point the boot record back at CrossInk's slot as
  the first thing it does after starting. Then any restart, crash or power-off
  lands in CrossInk. CrossInk's own `src/network/OtaBootSwitch.cpp` does this in
  about 80 lines (MIT); copy it and call
  `ota_boot::switchTo(esp_ota_get_next_update_partition(nullptr))` early in
  `setup()`.

CrossInk writes the boot record entry for the other firmware with state `NEW`.
A bootloader with app rollback turned on would boot it once and fall back to
CrossInk unless the firmware confirms itself. Whether the X3/X4 factory
bootloader does this is not known yet, and Arduino-ESP32 firmwares (eenk
included) confirm themselves at startup anyway, so do not count on it.

## Risks

- **The previous CrossInk is gone.** The spare slot normally keeps the last
  CrossInk version. Installing another firmware replaces it.
- **A firmware that never switches back** keeps the reader in it until you
  reflash CrossInk: over USB (unlocked readers), or from that firmware's own
  SD updater if it has one (eenk does).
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
  on a real eenk release; CI downloads the latest one.
- `tools/regression/scenarios/other-firmware.scn` and
  `other-firmware-ota-note.scn`: the screen in the simulator, where the spare
  slot is a file on the simulated SD card (`src/simulator/SimOtherFirmware.cpp`).
