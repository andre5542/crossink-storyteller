# Regression suite

These tests run the real firmware in the simulator, press its buttons, and compare what the screen shows. The simulator has the [memory and network limits of an X3 or X4](../../docs/simulator-device-limits.md). Every pull request runs the suite, and `storyteller-firmware.yml` only publishes a release if it passes.

On Linux, build the simulator first:

```bash
PLATFORMIO_BUILD_FLAGS="-Wno-narrowing -D__LINUX__ -std=gnu17" pio run -e simulator
```

Then run the tests:

```bash
python3 tools/regression/run.py                     # all the release tests
python3 tools/regression/run.py storyteller-*       # only some
python3 tools/regression/run.py --list
python3 tools/regression/run.py --update-references # accept the new screenshots
```

`regression-out/report.html` shows each result, the screenshots next to the references with the changed pixels in red, and the log. `report.md` has the same summary as text.

## What fails a scenario

| Check | What it finds |
|---|---|
| A `screen` or `wait` step takes too long | Hangs, and flows that end on the wrong screen |
| A `Loading` screen stays for more than 45 seconds (`--loading-limit`) | A frozen screen |
| A dialog has the same button twice in a row | A doubled button |
| A line in the log about a crash, a failed allocation, an assertion, a sanitizer, or a stack overflow | Crashes, and memory that runs out on a real reader |
| Free memory goes below the scenario's `heap-min-free` or `heap-min-block` | Higher memory use, before it becomes a crash |
| More than 0.05% of the pixels differ from `reference/<scenario>/<name>.png` | Changes in the layout |
| The simulator stops with an error | Anything else |

After a crash, `crash-backtrace.txt` is next to `serial.log`.

## Scenarios

Each file in `scenarios/` starts with a comment that says what it tests. To see them all:

```bash
grep -m3 '^#' tools/regression/scenarios/*.scn
```

The scenarios with the tag `gate` must pass before a release. The others only run when you name them. `language-download` uses the live catalog on GitHub. A pull request that adds a text fails it until the catalog is published after the merge, so CI only reports it.

The Storyteller scenarios start `scripts/mock_storyteller_server.py` with the EPUBs in `test/epubs`. The Readeck scenarios start `scripts/mock_readeck_server.py` on port 8000, and install the plugin from `fixtures/readeck-plugin` (by TranquilMarmot, MIT license, unchanged). With `CROSSINK_LIVE_READECK=1`, they use a real Readeck on that port.

## Write a scenario

A `.scn` file has one step on each line. The top of `run.py` lists the steps. Most of them also work on the [device rig](../device-rig/README.md).

```
# What this scenario tests.
@tags gate
@storyteller --virtual 40 --page-size 20
screen What's New 30          # wait for text on screen
key BACK
screen Browse Files
key DOWN
key ENTER
shot home                     # compared with reference/<scenario>/home.png
screen-not OK \| OK           # must not be on screen
heap-min-free 50000
```

- Every bug fix adds or extends a scenario that fails without the fix.
- Use `screen` and not `sleep`. It waits for the text that a person would wait for, so the test is fast and reliable.
- Use `shot` only for a screen that does not change by itself, so not for a download.
- After a change to a screen, run with `--update-references`, look at the new pictures, and commit them.
- `@known-issue <text>` marks a scenario that fails because of a known bug. It does not block a release. When it passes again, the run says so, and you remove the line.

## How it works

- `scripts/simulator_test_hooks.py` changes the simulator library when you build it, so that it takes button presses, sleep, and screenshots from a folder (`CROSSINK_SIM_CONTROL`).
- `src/simulator/SimTestHooks.cpp` prints the text on the screen (`CROSSINK_SIM_SCREEN_TEXT=1`), saves exact screenshots, and prints a backtrace after a crash (`CROSSINK_SIM_CRASH_TRACE=1`). It uses no memory of the simulated reader.
- `platformio.ini` uses one fixed commit of the simulator library, `uxjulia/crossink-simulator`.

## What it cannot find

- Problems with real hardware: the speed of a card or a network, the e-ink panel, the buttons, deep sleep, and the battery.
- Exact memory use, because the 64-bit build multiplies it by an estimate. For a close result, use the 32-bit build, `pio run -e simulator-c3`, or a reader.
- What a real Storyteller server does differently from the mock server.

The text of a popup comes after the text of the screen below it, because the text collects until the screen is cleared.
