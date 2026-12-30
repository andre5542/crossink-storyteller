---
title: Other Firmware
nav_order: 7.7
---

# Other Firmware

With `Settings > System > Other Firmware`, you can run a second firmware on the reader and keep CrossInk. It starts from the spare slot, the part of the memory that normally keeps the last CrossInk version.

> I only tested this in an emulator, not on a real reader. Read [the risks](#risks) first.

| Name | What it is |
|---|---|
| [eenk](https://github.com/t0mg/eenk) | Interactive stories |
| [CrossPet](https://github.com/trilwu/crosspet) | An e-reader with a pet and games |
| [Typewriter](https://github.com/smalltomatowater-boop/crosspoint-reader-x3) | A text editor for Bluetooth LE keyboards, which saves `.txt` files in `/notes` |

You can also choose a `.bin` file of your own on the SD card.

## Start it

1. In `Other Firmware`, choose one and select `Download`. It comes from the newest release of that project, and the reader compares it with the checksum of the release. `Update` looks for a newer version.
2. Select `Start`. The reader copies the file into the spare slot and restarts into it. The next time, it only copies the file if the slot has something else.

The downloads stay in `/firmware` on the SD card, so you can start them again without Wi-Fi.

## Go back to CrossInk

Hold the front Right button while the reader starts. If the reader sleeps, hold Right and press the power button. If the other firmware crashes, CrossInk also starts again.

You can also use the other firmware's own switch. In eenk, it is `Options > Switch Firmware`.

When you start the other firmware, CrossInk makes a copy of its sign-in, Wi-Fi networks, OPDS servers, and recent books, and it restores them when you come back. This is necessary because CrossPet and Typewriter use the same files. Two things are not protected:

- If you add a Wi-Fi network in the other firmware, CrossInk does not get it.
- If you open a book in CrossPet or Typewriter, it can change your place in CrossInk.

## Risks

- The last CrossInk version is gone, because the other firmware uses its slot. A CrossInk update also replaces the other firmware, and the next `Start` copies it again.
- Do not use the update menu of the other firmware. It writes into CrossInk's slot, and you must then flash CrossInk again.
- eenk keeps its story in the memory where CrossInk keeps downloaded languages, so you can lose those and have to download them again.
- On a reader that is not an X3 or X4, or with an unusual file, the Right button does not work. If that firmware cannot switch back, you must flash CrossInk again over USB.

[How Other Firmware works](development/other-firmware.md) has the technical details.
