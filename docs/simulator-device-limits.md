# Simulator device limits

The simulator behaves like an Xteink X3 or X4 by default. The firmware gets the memory of the ESP32-C3, Wi-Fi and TLS use as much of it as on a real reader, and the network and the SD card have realistic speeds. So if something runs out of memory on the reader, it also does in the simulator.

To turn this off for one run, set `CROSSPOINT_SIM_DEVICE_LIMITS=0`. The `sticky-simulator` and `x4-pro-simulator` builds only use the limits if you set it to `1`.

## See how close you are

- `CROSSPOINT_SIM_HEAP_LOG=1` prints a `[SIMHEAP] low-water` line each time that free memory reaches a new low.
- `CROSSPOINT_SIM_HEAP_BACKTRACE=1` prints the call stack of each allocation that fails. To read the addresses, use `addr2line -C -f -e .pio/build/simulator/program`.

On a 64-bit computer, pointers and containers are about twice as large as on the C3. The simulator corrects this with an estimate: 1.35 bytes on the computer count as one on the reader (`CROSSPOINT_SIM_HOST_SCALE_PERCENT`). So screens with many pointers look a little worse than they are, and large buffers look a little better.

For exact sizes, use the 32-bit build. On Debian or Ubuntu:

```bash
scripts/setup_simulator_c3.sh    # only once
PLATFORMIO_BUILD_FLAGS="-Wno-narrowing -D__LINUX__" pio run -e simulator-c3
.pio/build/simulator-c3/program
```

If the 64-bit build runs out of memory, try the 32-bit build before you call it a bug.

## How it works

`src/simulator/DeviceLimits.cpp` has a fixed block of memory with the same two regions as the C3, and uses TLSF, the allocator of ESP-IDF. `scripts/simulator_device_limits.py` sends the firmware's `malloc`, `free`, and `new` to it. The simulator's own buffers stay outside.

| On the reader | In the simulator |
|---|---|
| `ESP.getFreeHeap` and the other heap functions | Read from the model. The largest block is rounded down as in ESP-IDF. |
| `malloc` fails | Returns `NULL` |
| `new` fails | Stops with a `[SIMHEAP] operator new(N) could not be satisfied` line. A reader restarts here. |
| `xTaskCreate` | Uses memory for the stack and the control block, and fails if they do not fit. `xTaskCreateStatic` uses none. |
| Wi-Fi is on | Uses 8 blocks for the driver, and limits the size of the largest block |
| A wolfSSL connection, for sync | Uses memory for the session, and more during the handshake |
| The ESP HTTP client, for updates | Uses memory for an mbedTLS session, with one block of 16.7 KB |
| Network and SD card | Have a latency and a speed |

## The numbers

| Variable | Default | Source |
| --- | --- | --- |
| `CROSSPOINT_SIM_HEAP_MAIN` | 235952 | The `default` build: the heap starts at 0x3FCA2D60, and the C3's usable DRAM ends at 0x3FCDC710. |
| `CROSSPOINT_SIM_HEAP_SECOND` | 8192 | The region of the ROM startup stack, which ESP-IDF adds to the heap after boot. |
| `CROSSPOINT_SIM_HEAP_RESERVE` | 83968 | What a real reader uses for ESP-IDF tasks, driver buffers, and SdFat. With this value, the home screen has about 134 KB free and a largest block of 131 KB. Real readers show 126 to 150 KB and 102 to 114 KB ([#2737](https://github.com/crosspoint-reader/crosspoint-reader/issues/2737), [#4754](https://github.com/crosspoint-reader/crosspoint-reader/issues/4754)). |
| `CROSSPOINT_SIM_WIFI_HEAP` | 51200 | Measured on an X4 ([#4754](https://github.com/crosspoint-reader/crosspoint-reader/issues/4754)). |
| `CROSSPOINT_SIM_WIFI_MAX_ALLOC` | 65524 | The largest block with Wi-Fi on, from the same logs. |
| `CROSSPOINT_SIM_TLS_HEAP` / `_TLS_HANDSHAKE_HEAP` | 22528 / 12288 | Estimate. The firmware's own limit, from tests on a reader, is 35 KB free and a block of 20 KB (`KOReaderSyncClient::MIN_FREE_HEAP_FOR_TLS`). With these values, a handshake needs 34 KB. |
| `CROSSPOINT_SIM_MBEDTLS_HEAP` / `_MBEDTLS_HANDSHAKE_HEAP` | 30720 / 12288 | Estimate, from the size of mbedTLS's record buffers (16 KB in, 4 KB out) and its contexts. |
| `CROSSPOINT_SIM_TASK_OVERHEAD` | 352 | The FreeRTOS control block on RISC-V. |
| `CROSSPOINT_SIM_NET_KBPS` / `_TLS_KBPS` | 600 / 250 | Estimate for a C3 on 2.4 GHz Wi-Fi, plain HTTP and wolfSSL. |
| `CROSSPOINT_SIM_NET_LATENCY_MS` / `_TLS_HANDSHAKE_MS` | 30 / 700 | Estimate. |
| `CROSSPOINT_SIM_SD_READ_KBPS` / `_SD_WRITE_KBPS` | 1200 / 400 | Estimate for SPI SD through SdFat. `0` means no limit. |

You can put these variables in a file, one `KEY=VALUE` on each line, and name it in `CROSSPOINT_SIM_DEVICE_PROFILE`. The [test rig](https://github.com/andre5542/crossink-storyteller/tree/main/tools/device-rig) can make this file from the log of your reader.

A home server costs less memory than the wolfSSL values above. These are measured with wolfSSL 5.7.2, compiled for 32 bits on a computer with the flags of the X3 and X4 build. A reader can be a little different, because it uses its hardware for SHA and AES.

| Server certificate | Handshake peak, not checked | Handshake peak, checked | Largest block |
| --- | --- | --- | --- |
| Home authority, P-256, TLS 1.3 | 15.9 KB | 18.6 KB | 1.3 KB |
| Home authority, RSA 2048, TLS 1.3 | 19.2 KB | 22.0 KB | 5.4 KB |
| Self-signed, RSA 4096, TLS 1.3 | 22.2 KB | 26.7 KB | 5.4 KB |
| P-256 under a P-384 and an RSA 4096 authority (as Let's Encrypt), TLS 1.3 | 15.9 KB | 38.6 KB | 6.4 KB |
| Home authorities above, TLS 1.2 | 29.9 KB | 30.3-30.6 KB | 6.4 KB |

An open connection keeps 4 to 5 KB, and 6 to 7 KB while a body arrives in records of 2 KB. If the server ignores the request for small records, this is 21 KB, with one block of 16.4 KB. Here, 1 KB is 1000 bytes.

## What the model does not cover

- The way that ESP-IDF splits the memory at boot. The limit on the largest block with Wi-Fi stands in for it.
- The depth of a task's stack. Another check in the simulator does this.
- Changes in the Wi-Fi speed, because the speeds are averages.

`scripts/run_simulator_smoke_test.py` turns the limits off, because its test copies use memory that a reader never needs. Add `--device-limits` to use them.

## Results

The lowest free memory, and the largest block at that time:

| Flow | 64-bit build (free / largest) | 32-bit build |
| --- | --- | --- |
| Boot to home | 134 KB / 131 KB | 130 KB / 125 KB |
| Storyteller "Download all" (18 books incl. a 24 MB EPUB, then a 300-book collection) | 76 KB / 72 KB | 80 KB / 76 KB |
| Check for Updates (network boot, Wi-Fi) | 94 KB free, 64.5 KB largest with Wi-Fi up | - |
| Storyteller over HTTPS with a checked home certificate: browse, sign in, cover, download, sync on sleep | 75 KB / 64.5 KB (plain HTTP: 90 KB / 64.5 KB) | - |
| Self-test over HTTPS with a checked home certificate | 35 KB / 30 KB (plain HTTP: 50 KB / 44 KB) | - |
| OPDS: Project Gutenberg over HTTPS, browse and download | 51 KB / 48 KB | - |
| Settings > Download Languages > German (live GitHub catalog over TLS) | 47 KB / 46 KB | 43 KB / 43 KB |
| `run_simulator_smoke_test.py --online-updates --device-limits` | 29 KB | 58 KB (failed at 34 KB largest block before the settings-capacity fix) |

