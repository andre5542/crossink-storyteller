# Test rig for a real X3 or X4

`rig.py` runs automatic tests on a reader that is connected to a laptop with its USB cable. You do not have to open the reader or solder anything.

It presses the buttons with a serial command, `CMD:KEY:<BUTTON>[:<holdMs>]`. Only the `device-rig` build has this command. The releases do not.

## What you need

- A laptop with Python 3.10 or later
- A USB-C cable that carries data
- Optional: a webcam with manual focus on a stand and a lamp at an angle, to see what the panel really shows
- Optional: a servo or solenoid, to press the power button

## Set up

1. Install the tools. For the camera tests, also install `opencv-python`, `pytesseract`, and the `tesseract` program.

   ```bash
   python3 -m pip install pyserial pillow esptool platformio
   ```

2. Find the reader's port. It shows as "ESP32 USB Serial/JTAG". On Linux, you must be in the `dialout` group, or `uucp` on Arch.

   ```bash
   python3 tools/device-rig/rig.py ports
   ```

3. Back up the whole flash. This takes a few minutes.

   ```bash
   python3 -m esptool --chip esp32c3 --port <PORT> read_flash 0x0 0x1000000 x3-backup.bin
   ```

4. Build and flash the rig firmware.

   ```bash
   pio run -e device-rig
   python3 tools/device-rig/rig.py flash .pio/build/device-rig/firmware.bin
   ```

To go back to normal firmware, use `Check for Updates`, or flash a release's `.bin` file with the same command.

## Run tests

```bash
python3 tools/device-rig/rig.py monitor                    # live log
python3 tools/device-rig/rig.py key DOWN                   # one press
python3 tools/device-rig/rig.py shot home.png              # exact screenshot
python3 tools/device-rig/rig.py run tools/device-rig/scenarios/smoke.txt --out rig-out
```

Add `--camera 0` to the last command to use the webcam. A scenario has one step on each line, and the top of `rig.py` explains the steps. If a step fails, the run stops and saves a screenshot. The `--out` folder has the log and the pictures.

The key names are the same as in the simulator, so you can try a scenario there first.

## Correct the simulator's memory figures

The [simulator's limits](../../docs/simulator-device-limits.md) come from public logs. To use the figures of your reader instead:

```bash
python3 tools/device-rig/rig.py run tools/device-rig/scenarios/calibrate.txt --out rig-out
python3 tools/device-rig/calibrate_heap.py rig-out/serial.log --sim .pio/build/simulator/program
CROSSPOINT_SIM_DEVICE_PROFILE=simulator-device-profile.env pio run -e simulator -t run_simulator
```

## Limits

- The USB port goes away while the reader sleeps, so the rig cannot wake it. Set the longest time before sleep, or press the power button with a servo.
- The command comes after the button hardware, so the rig cannot find problems with the real buttons.
- A line in the log can damage a screenshot. If this happens, take it again.
- If you interrupt a flash, you can flash again over the same port. The rig does not change the partition table.
- The reader charges during the tests, so its battery figures mean nothing then. To measure the battery, use a USB power meter.
