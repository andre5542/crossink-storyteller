#!/usr/bin/env python3
"""CrossInk regression suite: scripted end-to-end flows in the simulator.

Each scenario in tools/regression/scenarios/*.scn boots a fresh simulator (an
empty SD card, X3/X4 heap and network limits on), drives it with button
presses while it watches the serial log and the text on screen, and fails on:

  * a step that does not happen in time (hang, "Loading" that never ends);
  * a crash, an abort, a device-level out-of-memory, or a sanitizer report;
  * free heap or largest block below the scenario's floor;
  * a screenshot that differs from its saved reference image;
  * a "Loading..." screen that stays up longer than --loading-limit seconds;
  * a screen-not / expect-no pattern (e.g. a dialog listing "OK | OK").

Usage (from the CrossInk repo root, after `pio run -e simulator`):

  python3 tools/regression/run.py                    # every gate scenario
  python3 tools/regression/run.py storyteller-300    # one scenario (name or glob)
  python3 tools/regression/run.py --tag all          # include slow/network scenarios
  python3 tools/regression/run.py --update-references  # accept current screenshots

Output goes to regression-out/ (or --out): report.md, report.html, and one
folder per scenario with serial.log (the full simulator serial output),
screenshots, reference diffs and, on a crash, a symbolized backtrace.

Scenario files are one step per line ("#" starts a comment). The steps the
device rig (tools/device-rig/rig.py) also knows run on a real reader as well:

  key DOWN [hold-ms] [xN] press a button (N times): BACK ENTER LEFT RIGHT UP DOWN POWER
  wait <regex> [s]       wait until a serial log line matches (default 30 s)
  sleep <s>              wait a fixed time
  shot <name>            screenshot; compared with reference/<scenario>/<name>.png
  heap-min-free <bytes>  lowest free heap seen so far must be at least this
  heap-min-block <bytes> lowest largest-free-block seen so far must be at least this
  expect-no <regex>      no log line so far may match

Simulator-only steps (the rig skips them):

  log <regex> [s]        like wait, but a line logged at any time since boot counts
  screen <regex> [s]     wait until the text on screen matches (default 30 s)
  screen-not <regex>     the text on screen now must not match
  sd-file <path> <regex> the file at <path> on the simulated SD card exists and a line matches
  sd-no-file <path>      nothing exists at <path> on the simulated SD card
  sd-damage <glob>       overwrite the files that match on the simulated SD card (at least
                         one must) with bytes that mean nothing
  sd-damaged <glob>      the files that match still hold those bytes
  deep-sleep             put the reader to sleep (wake it with `key`)
  phone-moves <0..1> <xpath>  with @storyteller: another device saves this position for the
                         book whose position the reader last asked for
  server-answers <on|off|hang|refuse>  with @storyteller: from now on the server answers,
                         drops every request, keeps it waiting without a word, or
                         refuses the sign-in
  server-place <regex>   with @storyteller: that book's position on the server, written
                         "<device> <0..1> <reference>", matches
  quit                   end the run (also done after the last step)

Header lines, before the first step:

  @tags gate slow network      gate scenarios run by default and in CI
  @timeout 300                 the whole scenario's limit in seconds (default 240)
  @storyteller <mock args>     start scripts/mock_storyteller_server.py (fixture books
                               from test/epubs) and link the reader to it
  @tls <mode>                  with @storyteller: serve https as `localhost`, with throwaway
                               certificates made for the run. Modes: no-file (nothing on the
                               card), trusted (the right authority in /sync-server-ca.pem),
                               other-ca (a different authority there), wrong-name (the right
                               authority, a certificate for another name), bad-file (not a
                               certificate), down (trusted, but no server is listening)
  @auto-sync <triggers>        with @storyteller: the account's automatic sync triggers
                               (1 open, 2 close, 4 wake, 8 sleep; add them up), and
                               the open test network saved as a known network
  @opds                        with @storyteller: add the mock server to the OPDS server
                               list as a plain catalog (OPDS Browser, live, not the demo)
  @library-grid <count>        put <count> fixture books on the card, all in recent books,
                               with the library showing them as a grid
  @reader-book <fixture.epub>  put one fixture book on the card as the only recent book
  @synced-highlight <chapter> <position> <text>
                               with @reader-book: a highlight made on another device, as the last
                               sync with Storyteller saved it. Chapters count from 0; the position
                               (0 to 1) is how far into the chapter it starts, or - when unknown
  @plugin-events <event>...    install a fixture plugin subscribed to these firmware events
                               (<event>?<key>: only for books whose sidecar has <key>)
                               and turn Plugins on; its queue is
                               /plugins/regression-events/events.jsonl (nothing answers it)
  @readeck <mock args>         install the Readeck plugin and start scripts/mock_readeck_server.py on
                               port 8000, where the reader looks for it next to Storyteller. With
                               --signed-in the plugin already has its address and token. With
                               CROSSINK_LIVE_READECK=1, a real Readeck is expected there instead
  @article <id> <title>        an article downloaded from Readeck earlier; the last one is the newest
  @settings <json object>      merge these values into the reader's settings file
  @wifi                        offer one open Wi-Fi network
  @ota-fixture                 serve GitHub-shaped release feeds for Check for Updates
  @sd-text /path <text>         put a text file on the card (\\n is a line break)
  @sd-copy /path <file>         put a file of this repository on the card
  @firmware /path name version  put a small valid app image on the card
  @firmware-releases [name=mode]...
                               serve the projects behind Other Firmware (eenk, crosspet,
                               typewriter) as GitHub does, with made-up images of the real
                               sizes. Modes: ok, wrong-sum (the checksum is another file's),
                               no-sum (none given), too-large, cut-N (the first N transfers
                               stop partway), dead (no transfer ever sends a byte)
  @env KEY=VALUE               extra simulator environment
  @known-issue <text>          a failure is reported as XFAIL and does not fail the gate
  @smoke <args>                instead of steps: run scripts/run_simulator_smoke_test.py
"""

from __future__ import annotations

import argparse
import fnmatch
import html
import json
import os
import re
import shutil
import signal
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
SCENARIOS = HERE / "scenarios"
REFERENCES = HERE / "reference"
READER_LAYOUT = {"extraParagraphSpacing": 1, "paragraphAlignment": 0}  # 2.0 defaults
FIXTURE_BOOKS = ROOT / "test" / "epubs"
DAMAGE = b"\xffdamaged by the regression suite"  # 32 bytes: no size a saved place has

# Log lines that mean the firmware died or would have died on the device.
FATAL_PATTERNS = [
    r"\[CRASH\]",
    r"\[SIMHEAP\].*(failed|could not be satisfied)",
    r"std::bad_alloc",
    r"terminating due to uncaught exception",
    r"Assertion .* failed",
    r"AddressSanitizer|UndefinedBehaviorSanitizer|LeakSanitizer",
    r"stack overflow|Stack canary",
    r"Guru Meditation|abort\(\) was called",
]
MEM_RE = re.compile(r"\[MEM\].*?heap free=(\d+).*?maxAlloc=(\d+)")
LOW_WATER_RE = re.compile(r"\[SIMHEAP\] low-water: free=(\d+) largest=(\d+)")
SCREEN_PREFIX = "[SCREEN] "
LOADING_RE = re.compile(r"\bLoading\b", re.IGNORECASE)
# A dialog that lists the same button twice in a row ("Deleted 5 books. | OK | OK").
DUPLICATE_BUTTON_RE = re.compile(r"(?:^| \| )(OK|Cancel|Delete|Yes|No|Done|Retry|Close|Keep|Stop)( \| \1)+(?: \||$)")


class StepFailure(Exception):
    pass


# --------------------------------------------------------------------------
# Simulator process


class Simulator:
    """One simulator process: its serial log, screen text and control folder."""

    def __init__(self, program: Path, workdir: Path, env: dict, log_path: Path, loading_limit: float):
        self.ctl = workdir / "ctl"
        self.ctl.mkdir(parents=True, exist_ok=True)
        self.lines: list[str] = []
        self.screens: list[tuple[float, str]] = []  # (time, text)
        self.cond = threading.Condition()
        self.seq = 0
        self.server_url = ""  # the mock Storyteller server, for /mock hooks
        self.loading_limit = loading_limit
        self.health_checks = True  # off while taking the failure screenshot
        self.log = log_path.open("w", encoding="utf-8", errors="replace")
        self.started = time.monotonic()
        env = dict(env)
        env["CROSSINK_SIM_CONTROL"] = str(self.ctl)
        self.proc = subprocess.Popen(
            [str(program)], cwd=workdir, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            start_new_session=True,
        )
        self.reader = threading.Thread(target=self._read, daemon=True)
        self.reader.start()

    def _read(self) -> None:
        assert self.proc.stdout is not None
        for raw in self.proc.stdout:
            line = raw.decode("utf-8", "replace").rstrip("\n")
            stamp = time.monotonic() - self.started
            self.log.write(f"{stamp:9.3f} {line}\n")
            self.log.flush()
            with self.cond:
                self.lines.append(line)
                if line.startswith(SCREEN_PREFIX):
                    self.screens.append((time.monotonic(), line[len(SCREEN_PREFIX):]))
                self.cond.notify_all()
        with self.cond:
            self.cond.notify_all()

    # -- state ------------------------------------------------------------
    @property
    def alive(self) -> bool:
        return self.proc.poll() is None

    @property
    def screen(self) -> str:
        with self.cond:
            return self.screens[-1][1] if self.screens else ""

    def check_health(self) -> None:
        """Raise if the firmware crashed, ran out of heap or sat on Loading."""
        if not self.health_checks:
            return
        with self.cond:
            for line in self.lines[-400:]:
                for pattern in FATAL_PATTERNS:
                    if re.search(pattern, line):
                        raise StepFailure(f"fatal log line: {line.strip()[:200]}")
            if self.screens:
                dup = DUPLICATE_BUTTON_RE.search(self.screens[-1][1])
                if dup:
                    raise StepFailure(f"a dialog shows the {dup.group(1)!r} button twice: {self.screens[-1][1][-160:]!r}")
            if self.screens and self.loading_limit > 0:
                since, text = self.screens[-1]
                if LOADING_RE.search(text) and time.monotonic() - since > self.loading_limit:
                    raise StepFailure(
                        f"stuck on a Loading screen for more than {self.loading_limit:g} s: {text[:160]!r}")

    # -- input ------------------------------------------------------------
    def send(self, command: str) -> None:
        self.seq += 1
        tmp = self.ctl / f"{self.seq:08d}.tmp"
        tmp.write_text(command + "\n")
        tmp.rename(self.ctl / f"{self.seq:08d}.cmd")
        # The firmware takes one command per input poll; wait until it is gone
        # so that two presses never land in the same frame.
        deadline = time.monotonic() + 10
        while (self.ctl / f"{self.seq:08d}.cmd").exists():
            if not self.alive:
                raise StepFailure("the simulator exited")
            if time.monotonic() > deadline:
                raise StepFailure(f"the firmware did not take input {command!r} within 10 s (input loop blocked?)")
            time.sleep(0.01)

    def key(self, name: str, hold_ms: int = 80) -> None:
        name = {"CONFIRM": "ENTER", "SELECT": "ENTER"}.get(name.upper(), name.upper())
        self.send(f"{name}:{hold_ms}")
        # Let the press finish and the firmware react before the next step.
        time.sleep(hold_ms / 1000 + 0.35)

    # -- waiting ----------------------------------------------------------
    def wait_for(self, predicate, timeout: float, what: str) -> None:
        deadline = time.monotonic() + timeout
        with self.cond:
            while True:
                if predicate():
                    return
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    break
                if not self.alive and not self.reader.is_alive():
                    raise StepFailure(f"the simulator exited (status {self.proc.returncode}) while waiting for {what}")
                self.cond.wait(min(remaining, 0.5))
                self.cond.release()
                try:
                    self.check_health()
                finally:
                    self.cond.acquire()
        raise StepFailure(f"timed out after {timeout:g} s waiting for {what}; screen: {self.screen[:200]!r}")

    def wait_log(self, pattern: str, timeout: float, start: int) -> None:
        rx = re.compile(pattern)
        self.wait_for(lambda: any(rx.search(line) for line in self.lines[start:]), timeout, f"log /{pattern}/")

    def wait_screen(self, pattern: str, timeout: float) -> None:
        rx = re.compile(pattern)
        self.wait_for(lambda: bool(self.screens) and rx.search(self.screens[-1][1]) is not None, timeout,
                      f"screen /{pattern}/")

    def settle(self, quiet: float = 0.8, timeout: float = 15) -> None:
        """Wait until no new screen has been drawn for `quiet` seconds."""
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            with self.cond:
                last = self.screens[-1][0] if self.screens else self.started
            if time.monotonic() - last >= quiet:
                return
            time.sleep(0.1)

    def shot(self, path: Path) -> Path:
        from PIL import Image

        self.settle()
        pgm = path.with_suffix(".pgm")
        mark = len(self.lines)
        self.send(f"SHOT:{pgm}")
        self.wait_log(re.escape(f"[SIMTEST] shot {pgm}"), 10, mark)
        header = pgm.read_bytes()[:64].decode("latin-1")
        orientation = int(re.search(r"# orientation (\d+)", header).group(1))
        img = Image.open(pgm)
        # GfxRenderer::Orientation: Portrait, LandscapeClockwise, PortraitInverted, LandscapeCounterClockwise
        rotate = {0: Image.ROTATE_270, 1: Image.ROTATE_180, 2: Image.ROTATE_90}.get(orientation)
        if rotate is not None:
            img = img.transpose(rotate)
        img.convert("L").save(path)
        pgm.unlink()
        return path

    def heap_lows(self) -> tuple[int | None, int | None]:
        free = block = None
        with self.cond:
            for line in self.lines:
                m = LOW_WATER_RE.search(line) or MEM_RE.search(line)
                if m:
                    f, b = int(m.group(1)), int(m.group(2))
                    free = f if free is None else min(free, f)
                    block = b if block is None else min(block, b)
        return free, block

    def stop(self) -> None:
        if self.alive:
            try:
                self.send("QUIT")
            except StepFailure:
                pass
            try:
                self.proc.wait(timeout=8)
            except subprocess.TimeoutExpired:
                os.killpg(self.proc.pid, signal.SIGKILL)
                self.proc.wait()
        self.reader.join(timeout=5)
        self.log.close()


# --------------------------------------------------------------------------
# Scenario parsing


@dataclass
class Scenario:
    path: Path
    name: str
    tags: set = field(default_factory=set)
    timeout: float = 240
    storyteller: list | None = None
    wifi: bool = False
    auto_sync: int = 0
    tls: str = ""
    ota_fixture: bool = False
    env: dict = field(default_factory=dict)
    known_issue: str = ""
    opds: bool = False
    library_grid: int = 0
    reader_book: str = ""
    synced_highlights: list = field(default_factory=list)  # (chapter, position or None, text)
    firmware: list = field(default_factory=list)  # (sd path, project name, version)
    firmware_releases: dict | None = None  # name -> mode
    sd_text: list = field(default_factory=list)  # (sd path, contents)
    sd_copy: list = field(default_factory=list)  # (sd path, file in the repository)
    plugin_events: list = field(default_factory=list)
    readeck: list | None = None
    articles: list = field(default_factory=list)  # (bookmark id, title)
    settings: dict = field(default_factory=dict)
    smoke: list | None = None
    steps: list = field(default_factory=list)  # (line number, text)


def load_scenario(path: Path) -> Scenario:
    sc = Scenario(path=path, name=path.stem)
    for number, raw in enumerate(path.read_text().splitlines(), 1):
        line = raw.split(" #", 1)[0].strip() if not raw.lstrip().startswith("#") else ""
        if not line:
            continue
        if line.startswith("@"):
            head, _, rest = line[1:].partition(" ")
            rest = rest.strip()
            if head == "tags":
                sc.tags = set(rest.split())
            elif head == "timeout":
                sc.timeout = float(rest)
            elif head == "storyteller":
                sc.storyteller = rest.split()
                sc.wifi = True
            elif head == "tls":
                if rest not in TLS_MODES:
                    raise ValueError(f"{path.name}:{number}: unknown @tls mode {rest}")
                sc.tls = rest
            elif head == "auto-sync":
                sc.auto_sync = int(rest)
            elif head == "opds":
                sc.opds = True
            elif head == "library-grid":
                sc.library_grid = int(rest)
            elif head == "reader-book":
                sc.reader_book = rest
            elif head == "synced-highlight":
                chapter, position, text = rest.split(" ", 2)
                sc.synced_highlights.append(
                    (int(chapter), None if position == "-" else float(position), text.replace("\\n", "\n")))
            elif head == "sd-text":
                sd_path, _, text = rest.partition(" ")
                sc.sd_text.append((sd_path, text))
            elif head == "sd-copy":
                sd_path, source = rest.split()
                sc.sd_copy.append((sd_path, source))
            elif head == "firmware-releases":
                sc.firmware_releases = dict(part.split("=") for part in rest.split())
            elif head == "firmware":
                sd_path, name, version = rest.split()
                sc.firmware.append((sd_path, name, version))
            elif head == "plugin-events":
                sc.plugin_events = rest.split()
            elif head == "readeck":
                sc.readeck = rest.split()
                sc.wifi = True
            elif head == "article":
                bookmark, _, title = rest.partition(" ")
                sc.articles.append((bookmark, title))
            elif head == "settings":
                sc.settings.update(json.loads(rest))
            elif head == "wifi":
                sc.wifi = True
            elif head == "ota-fixture":
                sc.ota_fixture = True
                sc.wifi = True
            elif head == "env":
                k, _, v = rest.partition("=")
                sc.env[k.strip()] = v.strip()
            elif head == "known-issue":
                sc.known_issue = rest
            elif head == "smoke":
                sc.smoke = rest.split()
            else:
                raise ValueError(f"{path.name}:{number}: unknown header @{head}")
        else:
            sc.steps.append((number, line))
    return sc


# --------------------------------------------------------------------------
# Fixtures

TLS_MODES = ("no-file", "trusted", "other-ca", "wrong-name", "bad-file", "down")


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def start_storyteller(args: list, work: Path, out: Path):
    books = work / "storyteller-books"
    books.mkdir()
    # A handful of real, small EPUBs; big catalogs come from --virtual/--collection.
    for i, src in enumerate(sorted(FIXTURE_BOOKS.glob("test_*.epub"))[:6]):
        title = src.stem.replace("test_", "").replace("_", " ").title()
        shutil.copy2(src, books / f"{title} - Fixture Author.epub")
    port = free_port()
    log = (out / "storyteller-server.log").open("w")
    proc = subprocess.Popen(
        [sys.executable, str(ROOT / "scripts" / "mock_storyteller_server.py"), "--books", str(books),
         "--port", str(port), *args],
        stdout=log, stderr=subprocess.STDOUT,
    )
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline:
        try:
            socket.create_connection(("127.0.0.1", port), timeout=0.5).close()
            break
        except OSError:
            time.sleep(0.2)
    else:
        proc.kill()
        raise StepFailure("mock Storyteller server did not start")
    return proc, f"http://127.0.0.1:{port}"


def make_certificates(folder: Path, name: str) -> dict:
    """A throwaway authority, a certificate it signs for `name`, and a second,
    unrelated authority. Made for each run, so no key is kept in the repository."""
    folder.mkdir()

    def openssl(*args: str) -> None:
        subprocess.run(["openssl", *args], cwd=folder, check=True, capture_output=True)

    for authority in ("ca", "other-ca"):
        openssl("req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes", "-days", "2",
                "-subj", f"/CN=Regression {authority}", "-keyout", f"{authority}.key", "-out", f"{authority}.pem")
    openssl("req", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes", "-subj", f"/CN={name}",
            "-keyout", "server.key", "-out", "server.csr")
    (folder / "server.ext").write_text(f"subjectAltName=DNS:{name}\nbasicConstraints=CA:FALSE\n")
    openssl("x509", "-req", "-in", "server.csr", "-CA", "ca.pem", "-CAkey", "ca.key", "-CAcreateserial", "-days", "2",
            "-extfile", "server.ext", "-out", "server.pem")
    return {"ca": folder / "ca.pem", "other-ca": folder / "other-ca.pem", "cert": folder / "server.pem",
            "key": folder / "server.key"}


def seed_server_certificate(sd: Path, mode: str, certificates: dict) -> None:
    """The authority the reader checks the sync server against."""
    path = sd / "sync-server-ca.pem"
    if mode == "bad-file":
        path.write_text("not a certificate\n")
    elif mode != "no-file":
        shutil.copy2(certificates["other-ca" if mode == "other-ca" else "ca"], path)


def seed_storyteller_account(sd: Path, base_url: str, auto_sync: int = 0) -> None:
    path = sd / ".crosspoint" / "koreader.json"
    path.parent.mkdir(parents=True, exist_ok=True)
    account = {"cfgVersion": 3, "username": "reader", "password": "secret", "serverUrl": base_url, "serverType": 3}
    if auto_sync:
        account["autoSyncTriggers"] = auto_sync
        # The settings of a reader linked today: ask when the server is ahead,
        # stay when it is behind. Without them this reads as an older file.
        account.update(syncNewer=1, syncOlder=2)
        # Automatic sync only uses a network the reader already knows.
        (path.parent / "wifi.json").write_text(json.dumps({
            "lastConnectedSsid": "regression-wifi",
            "credentials": [{"ssid": "regression-wifi", "password_obf": ""}],
        }))
    path.write_text(json.dumps(account))


def seed_library_grid(sd: Path, count: int) -> None:
    """`count` fixture books on the card, all in recent books, with the library
    showing recent books as a grid."""
    books = sd / "Books"
    books.mkdir(parents=True, exist_ok=True)
    sources = sorted(FIXTURE_BOOKS.glob("test_*.epub"))
    recent = []
    for i in range(count):
        src = sources[i % len(sources)]
        name = f"Grid Book {i + 1:02d}.epub"
        shutil.copy2(src, books / name)
        recent.append({"path": f"/Books/{name}", "title": f"Grid Book {i + 1:02d}", "author": "Fixture Author",
                       "coverBmpPath": "", "coverState": 0})
    state = sd / ".crosspoint"
    state.mkdir(parents=True, exist_ok=True)
    (state / "recent.json").write_text(json.dumps({"books": recent}))
    (state / "crossink-settings.json").write_text(json.dumps({"recentBooksView": 1, "librarySortMethod": 4}))


def seed_reader_book(sd: Path, fixture: str) -> None:
    """One fixture book on the card as the only recent book, so Home opens on it."""
    books = sd / "Books"
    books.mkdir(parents=True, exist_ok=True)
    shutil.copy2(FIXTURE_BOOKS / fixture, books / fixture)
    state = sd / ".crosspoint"
    state.mkdir(parents=True, exist_ok=True)
    title = Path(fixture).stem
    (state / "recent.json").write_text(json.dumps({"books": [
        {"path": f"/Books/{fixture}", "title": title, "author": "Fixture Author", "coverBmpPath": "",
         "coverState": 0}]}))


def seed_synced_highlights(sd: Path, fixture: str, highlights: list) -> None:
    """The book's clippings file as StorytellerClippings::download leaves it (src/ClippingStore.cpp, version 7)."""
    import struct
    import zlib

    book = f"/Books/{fixture}"

    def string(value: str) -> bytes:
        return struct.pack("<I", len(value.encode())) + value.encode()

    data = struct.pack("<BH", 7, len(highlights)) + string(Path(fixture).stem) + string("Fixture Author") + string(book)
    data += struct.pack("<H", 0)  # no deletions waiting to be sent
    none = 0xFFFFFFFF
    for number, (chapter, position, text) in enumerate(highlights):
        page, pages = (0, 1) if position is None else (round(position * 10000), 10001)
        data += struct.pack("<8H", chapter, page, page, pages, 0, 0, 0, 0xFFFF)
        data += struct.pack("<IIHII", 1767225600 + number, 0, 0xFFFF, none, none)
        data += string(f"0123456789abcdef{number:032x}") + struct.pack("<B48s", 2, b"Made on another device")
        data += struct.pack("<H", len(text.encode())) + text.encode()
    folder = sd / ".crosspoint" / "clippings"
    folder.mkdir(parents=True, exist_ok=True)
    (folder / f"epub_{zlib.crc32(book.encode())}.bin").write_bytes(data)


def make_app_image(name: str, version: str, payload: int = 0x30001) -> bytes:
    """A valid ESP32-C3 app image (header, one segment opening with an
    esp_app_desc_t, XOR checksum, SHA-256 trailer) for the Other Firmware
    screen. Mirrors test/other_firmware/OtherFirmwareTest.cpp."""
    import hashlib
    import struct

    img = bytearray(32 + payload)
    img[0], img[1], img[12], img[23] = 0xE9, 1, 5, 1
    struct.pack_into("<I", img, 28, payload)
    pattern = bytes((i * 7 + 11) & 0xFF for i in range(32, 32 + 256))
    img[32:] = (pattern * (payload // 256 + 1))[:payload]
    desc = 32
    struct.pack_into("<I", img, desc, 0xABCD5432)
    img[desc + 0x10:desc + 0x30] = version.encode()[:31].ljust(32, b"\0")
    img[desc + 0x30:desc + 0x50] = name.encode()[:31].ljust(32, b"\0")
    img[desc + 0x90:desc + 0xB0] = hashlib.sha256((name + version).encode()).digest()
    checksum = 0xEF
    for value in range(256):
        if img.count(value, 32) & 1:
            checksum ^= value
    img.extend(b"\0" * ((len(img) + 16) // 16 * 16 - len(img)))
    img[-1] = checksum
    img.extend(hashlib.sha256(img).digest())
    return bytes(img)


# Other Firmware's projects: owner/name, release tag, file name, its real size on 2026-12-22.
FIRMWARE_PROJECTS = {
    "eenk": ("t0mg/eenk", "v0.2.3", "x3x4-firmware.bin", 3471584),
    "crosspet": ("trilwu/crosspet", "v1.8.4", "firmware.bin", 5292128),
    "typewriter": ("smalltomatowater-boop/crosspoint-reader-x3", "v1.4.10", "firmware.bin", 5891904),
}


def start_firmware_releases(modes: dict, certificates: dict):
    """GitHub's release API and downloads for FIRMWARE_PROJECTS: the answer lists
    several files, and a download redirects to an object store that takes Range.
    Served over https, so the simulator charges the memory a real connection takes."""
    import hashlib
    import http.server

    served = {}
    for name, (repo, tag, asset, size) in FIRMWARE_PROJECTS.items():
        mode = modes.get(name, "ok")
        # Header, checksum padding and SHA-256 take 80 bytes of the file.
        image = make_app_image("arduino-lib-builder" if name != "eenk" else name, tag, size - 80)
        served[name] = {"repo": repo, "tag": tag, "asset": asset, "image": image, "mode": mode,
                        "cuts": int(mode[4:]) if mode.startswith("cut-") else 0}

    class Handler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, *args):
            pass

        def reply(self, code: int, body: bytes, headers: dict) -> None:
            self.send_response(code)
            for key, value in {"Content-Length": str(len(body)), "Connection": "close", **headers}.items():
                self.send_header(key, value)
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            base = f"https://localhost:{self.server.server_address[1]}"
            path = self.path.split("?")[0]
            for name, item in served.items():
                image, mode = item["image"], item["mode"]
                if path == f"/repos/{item['repo']}/releases/latest":
                    asset = {"name": item["asset"], "size": len(image) + (2 << 20 if mode == "too-large" else 0),
                             "digest": "sha256:" + hashlib.sha256(b"other" if mode == "wrong-sum" else image).hexdigest(),
                             "browser_download_url": f"{base}/{item['repo']}/releases/download/{item['tag']}/{item['asset']}"}
                    if mode == "no-sum":
                        asset["digest"] = None
                    decoy = {"name": "bootloader.bin", "size": 18672, "digest": "sha256:" + "0" * 64,
                             "browser_download_url": f"{base}/missing.bin"}
                    body = {"tag_name": item["tag"], "name": item["tag"], "draft": False, "prerelease": False,
                            "author": {"login": "someone", "id": 1}, "assets": [decoy, asset], "body": "Notes. " * 300}
                    return self.reply(200, json.dumps(body).encode(), {"Content-Type": "application/json"})
                if path == f"/{item['repo']}/releases/download/{item['tag']}/{item['asset']}":
                    return self.reply(302, b"", {"Location": f"{base}/objects/{name}?sig=" + "a" * 900})
                if path == f"/objects/{name}":
                    start = int(re.match(r"bytes=(\d+)-", self.headers.get("Range", "bytes=0-"))[1])
                    self.send_response(206 if start else 200)
                    self.send_header("Content-Length", str(len(image) - start))
                    self.send_header("ETag", f'"{name}"')
                    self.send_header("Connection", "close")
                    if start:
                        self.send_header("Content-Range", f"bytes {start}-{len(image) - 1}/{len(image)}")
                    self.end_headers()
                    end = len(image)
                    if mode == "dead":
                        end = start
                    elif item["cuts"] > 0:
                        item["cuts"] -= 1
                        end = min(end, start + len(image) // 4)
                    self.wfile.write(image[start:end])
                    self.close_connection = True
                    return None
            return self.reply(404, b"", {})

    class Server(http.server.ThreadingHTTPServer):
        daemon_threads = True

        def handle_error(self, request, client_address):  # a cut or cancelled transfer
            pass

    server = Server(("127.0.0.1", 0), Handler)
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(certificates["cert"], certificates["key"])
    server.socket = context.wrap_socket(server.socket, server_side=True)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server, f"https://localhost:{server.server_address[1]}"


def seed_firmware(sd: Path, entries: list) -> None:
    for sd_path, name, version in entries:
        dest = sd / sd_path.lstrip("/")
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(make_app_image(name, version))


def seed_event_plugin(sd: Path, events: list) -> None:
    """A plugin subscribed to `events`. Port 9 answers nothing, so events stay in its queue."""
    plugin = sd / "plugins" / "regression-events"
    plugin.mkdir(parents=True, exist_ok=True)
    (plugin / "manifest.json").write_text(json.dumps({"name": "regression-events", "title": "Regression events"}))
    (plugin / "device.json").write_text(json.dumps({"events": {
        name: {"request": {"method": "POST", "url": "http://127.0.0.1:9/"}, **({"require_meta": key} if key else {})}
        for name, _, key in (event.partition("?") for event in events)}}))


def seed_readeck_plugin(sd: Path, signed_in: bool) -> None:
    plugin = sd / "plugins" / "readeck"
    shutil.copytree(HERE / "fixtures" / "readeck-plugin", plugin)
    if signed_in:
        (plugin / "config.json").write_text(json.dumps({"server": "http://127.0.0.1:8000", "exclude_labels": ""}))
        (plugin / "token.json").write_text(json.dumps({"access_token": "made-up-token"}))


def seed_articles(sd: Path, articles: list) -> None:
    folder = sd / "Readeck"
    folder.mkdir()
    sys.path.insert(0, str(ROOT / "scripts"))
    from mock_readeck_server import article_epub

    for hours_ago, (bookmark, title) in enumerate(reversed(articles), 1):
        path = folder / f"{title}.epub"
        path.write_bytes(article_epub(title, "Example Weekly"))
        (folder / f"{title}.epub.meta.json").write_text(json.dumps({"readeck_id": bookmark}))
        os.utime(path, (time.time() - hours_ago * 3600,) * 2)


def start_readeck(args: list, out: Path):
    proc = subprocess.Popen(
        [sys.executable, str(ROOT / "scripts" / "mock_readeck_server.py"), *args],
        stdout=(out / "readeck-server.log").open("w"), stderr=subprocess.STDOUT)
    for _ in range(75):
        if proc.poll() is not None:
            break
        try:
            socket.create_connection(("127.0.0.1", 8000), timeout=0.5).close()
            return proc
        except OSError:
            time.sleep(0.2)
    proc.kill()
    raise StepFailure("mock Readeck server did not start (is port 8000 taken?)")


def merge_settings(sd: Path, values: dict) -> None:
    """Add `values` to the reader's settings file."""
    path = sd / ".crosspoint" / "crossink-settings.json"
    path.parent.mkdir(parents=True, exist_ok=True)
    current = json.loads(path.read_text()) if path.exists() else {}
    current.update(values)
    path.write_text(json.dumps(current))


def seed_opds_catalog(sd: Path, base_url: str) -> None:
    """The mock server's OPDS feed as the reader's only OPDS server."""
    path = sd / ".crosspoint" / "opds.json"
    path.parent.mkdir(parents=True, exist_ok=True)
    server = {"name": "Mock OPDS", "url": base_url + "/opds/v1", "username": "reader", "password": "secret"}
    path.write_text(json.dumps({"servers": [server]}))


# --------------------------------------------------------------------------
# Screenshots


def compare_shot(actual: Path, reference: Path, diff_path: Path, tolerance: float) -> tuple[bool, str]:
    from PIL import Image, ImageChops

    if not reference.exists():
        return False, "no reference image (run with --update-references to accept it)"
    a = Image.open(actual).convert("L")
    b = Image.open(reference).convert("L")
    if a.size != b.size:
        return False, f"size {a.size} differs from reference {b.size}"
    diff = ImageChops.difference(a, b).point(lambda v: 255 if v > 64 else 0)
    changed = sum(1 for v in diff.getdata() if v)
    share = changed / (a.size[0] * a.size[1])
    if changed == 0:
        return True, "identical"
    # Red where pixels changed, over a faded copy of the reference.
    overlay = Image.merge("RGB", (b.point(lambda v: 160 + v // 3),) * 3)
    red = Image.new("RGB", a.size, (220, 0, 0))
    overlay.paste(red, mask=diff)
    overlay.save(diff_path)
    ok = share <= tolerance
    return ok, f"{changed} pixels differ ({share:.3%}, tolerance {tolerance:.3%})"


# --------------------------------------------------------------------------
# Running


@dataclass
class Result:
    name: str
    status: str  # PASS FAIL XFAIL XPASS
    seconds: float
    detail: str = ""
    shots: list = field(default_factory=list)  # (name, actual, reference, diff, ok, note)
    heap: tuple = (None, None)
    known_issue: str = ""


def base_env(args, sd: Path) -> dict:
    env = os.environ.copy()
    env.update({
        "CROSSPOINT_SIM_SD": str(sd),
        "CROSSINK_SIM_SCREEN_TEXT": "1",
        "CROSSINK_SIM_CRASH_TRACE": "1",
        "CROSSPOINT_SIM_DEVICE_LIMITS": "1",
        "CROSSPOINT_SIM_HEAP_LOG": "1",
        # Real HTTP to the fixture servers, not the built-in demo catalog.
        "CROSSINK_SIM_LIVE_OPDS": "1",
        "SDL_VIDEODRIVER": env.get("SDL_VIDEODRIVER", "dummy"),
    })
    if args.no_device_limits:
        env["CROSSPOINT_SIM_DEVICE_LIMITS"] = "0"
    return env


def symbolize(program: Path, log: Path, out: Path) -> None:
    """Turn the [CRASH] backtrace addresses into function names and lines."""
    text = log.read_text(errors="replace")
    if "[CRASH]" not in text or not shutil.which("addr2line"):
        return
    # PIE offsets of the firmware's own frames: "program(+0x5610db)".
    offsets = re.findall(r"program\(\+(0x[0-9a-f]+)\)", text.split("[CRASH]", 1)[1])
    if not offsets:
        return
    proc = subprocess.run(["addr2line", "-C", "-f", "-p", "-e", str(program), *offsets],
                          capture_output=True, text=True)
    (out / "crash-backtrace.txt").write_text(proc.stdout)


def server_place(sim: Simulator, move: dict | None = None) -> str:
    """The mock server's position for the book the reader last asked about;
    with `move`, another device saves that position first."""
    if not sim.server_url:
        raise StepFailure("needs @storyteller without @tls")
    request = urllib.request.Request(sim.server_url + "/mock/place",
                                     data=json.dumps(move).encode() if move else None)
    try:
        with urllib.request.urlopen(request, timeout=10) as reply:
            return json.load(reply).get("place", "")
    except OSError as exc:
        raise StepFailure(f"the mock server refused /mock/place: {exc}") from None


def server_answers(sim: Simulator, mode: str) -> None:
    if not sim.server_url:
        raise StepFailure("needs @storyteller without @tls")
    request = urllib.request.Request(sim.server_url + "/mock/answers", data=json.dumps({"mode": mode}).encode())
    try:
        urllib.request.urlopen(request, timeout=10).close()
    except OSError as exc:
        raise StepFailure(f"the mock server refused /mock/answers: {exc}") from None


def run_steps(sim: Simulator, sc: Scenario, out: Path, result: Result, args) -> None:
    mark = 0
    for number, line in sc.steps:
        cmd, _, arg = line.partition(" ")
        arg = arg.strip()
        label = f"{sc.path.name}:{number} {line}"
        sim.check_health()
        if not sim.alive:
            raise StepFailure(f"{label}: the simulator exited (status {sim.proc.returncode})")
        try:
            if cmd == "key":
                parts = arg.split()
                repeat = int(parts.pop()[1:]) if parts[-1].startswith("x") else 1
                mark = len(sim.lines)
                for _ in range(repeat):
                    sim.key(parts[0], int(parts[1]) if len(parts) > 1 else 80)
            elif cmd in ("wait", "log", "screen"):
                m = re.match(r"(.*?)(?:\s+(\d+(?:\.\d+)?))?$", arg)
                pattern, secs = m.group(1), float(m.group(2) or 30)
                if cmd in ("wait", "log"):
                    sim.wait_log(pattern, secs, mark if cmd == "wait" else 0)
                else:
                    sim.wait_screen(pattern, secs)
            elif cmd == "screen-not":
                sim.settle()
                if re.search(arg, sim.screen):
                    raise StepFailure(f"screen matches /{arg}/: {sim.screen[:200]!r}")
            elif cmd == "sleep":
                deadline = time.monotonic() + float(arg)
                while time.monotonic() < deadline:
                    sim.check_health()
                    time.sleep(0.2)
            elif cmd == "shot":
                actual = sim.shot(out / f"{arg}.png")
                reference = REFERENCES / sc.name / f"{arg}.png"
                if args.update_references:
                    reference.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy2(actual, reference)
                    result.shots.append((arg, actual, reference, None, True, "reference updated"))
                else:
                    diff = out / f"{arg}.diff.png"
                    ok, note = compare_shot(actual, reference, diff, args.pixel_tolerance)
                    result.shots.append((arg, actual, reference, diff if diff.exists() else None, ok, note))
                    if not ok:
                        raise StepFailure(f"screenshot {arg}: {note}")
            elif cmd in ("heap-min-free", "heap-min-block"):
                free, block = sim.heap_lows()
                low = free if cmd == "heap-min-free" else block
                if low is None:
                    raise StepFailure("no heap figures in the log (is CROSSPOINT_SIM_HEAP_LOG on?)")
                if low < int(arg):
                    raise StepFailure(f"lowest {'free heap' if cmd == 'heap-min-free' else 'largest block'} "
                                      f"was {low} B, floor is {arg} B")
            elif cmd == "expect-no":
                hits = [h for h in sim.lines if re.search(arg, h)]
                if hits:
                    raise StepFailure(f"log has {hits[0].strip()[:200]!r}")
            elif cmd == "sd-file":
                # A path with spaces goes in quotes.
                quoted = re.match(r'"([^"]+)"\s+(.*)$', arg)
                path, pattern = quoted.groups() if quoted else arg.split(" ", 1) if " " in arg else (arg, "")
                pattern = pattern.strip()
                target = sim.ctl.parent / "sd" / path.lstrip("/")
                if not target.is_file():
                    raise StepFailure(f"no file {path} on the SD card")
                text = target.read_text(encoding="utf-8", errors="replace")
                if not re.search(pattern, text, re.MULTILINE):
                    raise StepFailure(f"{path} does not match /{pattern}/: {text[:300]!r}")
            elif cmd == "sd-no-file":
                if (sim.ctl.parent / "sd" / arg.lstrip("/")).exists():
                    raise StepFailure(f"{arg} exists")
            elif cmd in ("sd-damage", "sd-damaged"):
                files = sorted((sim.ctl.parent / "sd").glob(arg.lstrip("/")))
                if not files:
                    raise StepFailure(f"nothing on the SD card matches {arg}")
                for path in files:
                    if cmd == "sd-damage":
                        path.write_bytes(DAMAGE)
                    elif path.read_bytes() != DAMAGE:
                        raise StepFailure(f"{path.name} was written again: {path.read_bytes()[:40]!r}")
            elif cmd == "phone-moves":
                progression, _, xpath = arg.partition(" ")
                server_place(sim, {"progression": float(progression), "xpath": xpath.strip()})
            elif cmd == "server-answers":
                server_answers(sim, arg)
            elif cmd == "server-place":
                place = server_place(sim)
                if not re.search(arg, place):
                    raise StepFailure(f"the server has {place!r}")
            elif cmd == "deep-sleep":
                mark = len(sim.lines)
                sim.send("SLEEP")
                time.sleep(0.5)
            elif cmd == "quit":
                break
            else:
                raise StepFailure(f"unknown step {cmd!r}")
        except StepFailure as exc:
            raise StepFailure(f"{label}: {exc}") from None
        if args.verbose:
            print(f"    ok {label}", flush=True)


def run_scenario(sc: Scenario, args, program: Path, out_root: Path) -> Result:
    out = out_root / sc.name
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    started = time.monotonic()
    result = Result(sc.name, "PASS", 0, known_issue=sc.known_issue)
    if sc.smoke is not None:
        cmd = [sys.executable, str(ROOT / "scripts" / "run_simulator_smoke_test.py"), "--no-build", "--env", args.env,
               *sc.smoke]
        smoke_env = dict(os.environ, SDL_VIDEODRIVER=os.environ.get("SDL_VIDEODRIVER", "dummy"))
        with (out / "serial.log").open("w") as log:
            proc = subprocess.run(cmd, cwd=ROOT, env=smoke_env, stdout=log, stderr=subprocess.STDOUT,
                                  timeout=sc.timeout + 60)
        if proc.returncode != 0:
            tail = (out / "serial.log").read_text(errors="replace").strip().splitlines()[-3:]
            result.status, result.detail = "FAIL", f"smoke test exited {proc.returncode}: " + " / ".join(tail)
    else:
        work = Path(tempfile.mkdtemp(prefix=f"crossink-reg-{sc.name}-"))
        sd = work / "sd"
        sd.mkdir()
        env = base_env(args, sd)
        env.update(sc.env)
        helpers = []
        sim = None
        try:
            if sc.library_grid:
                seed_library_grid(sd, sc.library_grid)
            if sc.firmware:
                seed_firmware(sd, sc.firmware)
            for sd_path, text in sc.sd_text:
                dest = sd / sd_path.lstrip("/")
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_text(text.replace("\\n", "\n"))
            for sd_path, source in sc.sd_copy:
                dest = sd / sd_path.lstrip("/")
                dest.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(ROOT / source, dest)
            if sc.reader_book:
                seed_reader_book(sd, sc.reader_book)
                # CrossInk 2.1.0 defaults to the book's own paragraph layout. The
                # reader scenarios were measured with extra spacing and justified
                # text (word indices, page counts), so they keep that layout.
                merge_settings(sd, READER_LAYOUT)
                if sc.synced_highlights:
                    seed_synced_highlights(sd, sc.reader_book, sc.synced_highlights)
            if sc.plugin_events:
                seed_event_plugin(sd, sc.plugin_events)
                merge_settings(sd, {"pluginsEnabled": 1})
            if sc.readeck is not None:
                seed_readeck_plugin(sd, "--signed-in" in sc.readeck)
                merge_settings(sd, {"pluginsEnabled": 1, **READER_LAYOUT})
                if os.environ.get("CROSSINK_LIVE_READECK") != "1":
                    helpers.append(start_readeck([arg for arg in sc.readeck if arg != "--signed-in"], out))
            if sc.articles:
                seed_articles(sd, sc.articles)
            if sc.settings:
                merge_settings(sd, sc.settings)
            if sc.wifi:
                env.setdefault("CROSSPOINT_SIM_WIFI_NETWORKS", "regression-wifi:-40:open")
            if sc.storyteller is not None:
                mock_args = list(sc.storyteller)
                if sc.tls:
                    certificates = make_certificates(work / "certificates",
                                                     "elsewhere.test" if sc.tls == "wrong-name" else "localhost")
                    seed_server_certificate(sd, sc.tls, certificates)
                    mock_args += ["--tls-cert", str(certificates["cert"]), "--tls-key", str(certificates["key"])]
                server, base = start_storyteller(mock_args, work, out)
                helpers.append(server)
                if sc.tls:
                    # A certificate is issued to a name, so the reader uses one.
                    base = base.replace("http://127.0.0.1", "https://localhost")
                if sc.tls == "down":
                    server.kill()
                    server.wait()
                seed_storyteller_account(sd, base, sc.auto_sync)
                if sc.opds:
                    seed_opds_catalog(sd, base)
                    env["CROSSINK_SIM_LIVE_OPDS"] = "1"
            if sc.ota_fixture:
                sys.path.insert(0, str(ROOT / "scripts"))
                from run_simulator_smoke_test import start_ota_fixture_server

                ota, base = start_ota_fixture_server(work)
                helpers.append(ota)
                env["CROSSINK_SIM_OTA_STABLE_URL"] = base + "/releases/latest"
                env["CROSSINK_SIM_OTA_NIGHTLY_URL"] = base + "/releases?per_page=10"
            if sc.firmware_releases is not None:
                certificates = make_certificates(work / "github-certificates", "localhost")
                releases, base = start_firmware_releases(sc.firmware_releases, certificates)
                helpers.append(releases)
                env["CROSSINK_SIM_GITHUB_API"] = base
                # Stands in for the firmware's CA bundle: the simulator's HTTP client is curl.
                env["CURL_CA_BUNDLE"] = env["SSL_CERT_FILE"] = str(certificates["ca"])
            sim = Simulator(program, work, env, out / "serial.log", args.loading_limit)
            if sc.storyteller is not None and not sc.tls:
                sim.server_url = base
            watchdog = threading.Timer(sc.timeout, lambda: os.killpg(sim.proc.pid, signal.SIGKILL))
            watchdog.start()
            try:
                run_steps(sim, sc, out, result, args)
                time.sleep(0.5)
                sim.check_health()
            finally:
                watchdog.cancel()
            if time.monotonic() - started > sc.timeout:
                raise StepFailure(f"scenario took longer than its {sc.timeout:g} s limit")
        except StepFailure as exc:
            result.status, result.detail = "FAIL", str(exc)
            if sim is not None and sim.alive:
                sim.health_checks = False
                try:
                    sim.shot(out / "failure.png")
                except Exception:  # noqa: BLE001 - best effort
                    pass
        except Exception as exc:  # noqa: BLE001 - a runner bug must not hide the other scenarios
            result.status, result.detail = "FAIL", f"runner error: {exc!r}"
        finally:
            if sim is not None:
                result.heap = sim.heap_lows()
                sim.stop()
                if sim.proc.returncode not in (0, None) and result.status == "PASS":
                    result.status, result.detail = "FAIL", f"simulator exited with status {sim.proc.returncode}"
            for helper in helpers:
                if hasattr(helper, "shutdown"):
                    helper.shutdown()
                else:
                    helper.terminate()
                    try:
                        helper.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        helper.kill()
            shutil.rmtree(work, ignore_errors=True)
        symbolize(program, out / "serial.log", out)
    if sc.known_issue:
        result.status = {"FAIL": "XFAIL", "PASS": "XPASS"}[result.status]
    result.seconds = time.monotonic() - started
    return result


# --------------------------------------------------------------------------
# Reports


def write_reports(results: list[Result], out: Path, args) -> None:
    def fmt_heap(h):
        free, block = h
        return "-" if free is None else f"{free // 1024} KB / {block // 1024} KB"

    lines = ["# CrossInk regression suite", "",
             f"Commit: `{git_describe()}` · simulator env: `{args.env}` · "
             f"device limits: {'off' if args.no_device_limits else 'X3/X4'}", "",
             "| Scenario | Result | Time | Lowest free / largest block | Detail |",
             "| --- | --- | --- | --- | --- |"]
    for r in results:
        detail = r.detail or ""
        if r.known_issue:
            detail = f"known issue: {r.known_issue}. {detail}"
        lines.append(f"| {r.name} | {r.status} | {r.seconds:.0f} s | {fmt_heap(r.heap)} | "
                     f"{detail.replace('|', '/')[:300]} |")
    (out / "report.md").write_text("\n".join(lines) + "\n")

    rows = []
    for r in results:
        cells = []
        for name, actual, reference, diff, ok, note in r.shots:
            rel = lambda p: os.path.relpath(p, out) if p else ""  # noqa: E731
            imgs = f'<img src="{html.escape(rel(actual))}" title="actual">'
            if reference.exists() and not args.update_references:
                imgs = f'<img src="{html.escape(os.path.relpath(reference, out))}" title="reference">' + imgs
            if diff:
                imgs += f'<img src="{html.escape(rel(diff))}" title="diff">'
            cells.append(f'<figure class="{"ok" if ok else "bad"}"><figcaption>{html.escape(name)}: '
                         f'{html.escape(note)}</figcaption>{imgs}</figure>')
        failure = out / r.name / "failure.png"
        if failure.exists():
            cells.append(f'<figure class="bad"><figcaption>screen at failure</figcaption>'
                         f'<img src="{html.escape(os.path.relpath(failure, out))}"></figure>')
        rows.append(f'<section><h2 class="{r.status.lower()}">{html.escape(r.name)}: {r.status}</h2>'
                    f'<p>{html.escape(r.detail)}</p><p><a href="{html.escape(r.name)}/serial.log">serial.log</a>'
                    f'</p>{"".join(cells)}</section>')
    (out / "report.html").write_text(
        "<!DOCTYPE html><meta charset=utf-8><title>CrossInk regression suite</title><style>"
        "body{font-family:system-ui,sans-serif;margin:2rem;max-width:1400px}img{width:240px;border:1px solid #999;"
        "margin:2px;image-rendering:pixelated}figure{display:inline-block;vertical-align:top;margin:.5rem}"
        "figcaption{font-size:.8rem;max-width:740px}.bad figcaption,h2.fail{color:#b00}h2.pass{color:#060}"
        "h2.xfail{color:#a60}</style><h1>CrossInk regression suite</h1>"
        f"<p>{html.escape(git_describe())}</p>" + "".join(rows))


def git_describe() -> str:
    try:
        return subprocess.run(["git", "describe", "--always", "--dirty"], cwd=ROOT, capture_output=True,
                              text=True).stdout.strip()
    except OSError:
        return "?"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("scenarios", nargs="*", help="scenario names or globs (default: every scenario with --tag)")
    parser.add_argument("--tag", default="gate", help="run scenarios with this tag; 'all' runs every scenario")
    parser.add_argument("--env", default="simulator", help="PlatformIO simulator environment (default: simulator)")
    parser.add_argument("--build", action="store_true", help="build the simulator first")
    parser.add_argument("--out", default=str(ROOT / "regression-out"))
    parser.add_argument("--update-references", action="store_true", help="save screenshots as the new references")
    parser.add_argument("--pixel-tolerance", type=float, default=0.0005,
                        help="share of pixels a screenshot may differ by (default 0.05%%)")
    parser.add_argument("--loading-limit", type=float, default=45,
                        help="seconds a Loading screen may stay up before the run fails (0: off)")
    parser.add_argument("--no-device-limits", action="store_true", help="turn the X3/X4 heap model off")
    parser.add_argument("--list", action="store_true", help="list scenarios and exit")
    parser.add_argument("-v", "--verbose", action="store_true")
    args = parser.parse_args()

    scenarios = [load_scenario(p) for p in sorted(SCENARIOS.glob("*.scn"))]
    if args.scenarios:
        scenarios = [s for s in scenarios if any(fnmatch.fnmatch(s.name, pat) for pat in args.scenarios)]
    elif args.tag != "all":
        scenarios = [s for s in scenarios if args.tag in s.tags]
    if args.list:
        for s in scenarios:
            print(f"{s.name:32} {' '.join(sorted(s.tags)):24} {s.known_issue}")
        return 0
    if not scenarios:
        print("No scenarios selected", file=sys.stderr)
        return 2

    if args.build:
        proc = subprocess.run(["pio", "run", "-e", args.env], cwd=ROOT)
        if proc.returncode:
            return proc.returncode
    build_dir = Path(os.environ.get("PLATFORMIO_BUILD_DIR", ROOT / ".pio" / "build"))
    program = build_dir / args.env / "program"
    if not program.exists():
        print(f"{program} not found; run `pio run -e {args.env}` first", file=sys.stderr)
        return 2
    libdeps = ROOT / ".pio" / "libdeps" / args.env / "simulator" / "src" / "HalGPIO.cpp"
    if libdeps.exists() and "crossink-sim-test-hooks" not in libdeps.read_text(errors="replace"):
        print("The simulator was built without the regression control channel "
              "(scripts/simulator_test_hooks.py did not patch HalGPIO.cpp); rebuild it.", file=sys.stderr)
        return 2

    out = Path(args.out).resolve()  # the simulator runs in its own folder
    out.mkdir(parents=True, exist_ok=True)
    results = []
    for sc in scenarios:
        print(f"[regression] {sc.name} ...", flush=True)
        r = run_scenario(sc, args, program, out)
        results.append(r)
        print(f"[regression] {sc.name}: {r.status} ({r.seconds:.0f} s) {r.detail}", flush=True)
    write_reports(results, out, args)
    failed = [r for r in results if r.status == "FAIL"]
    print(f"\n{len(results) - len(failed)}/{len(results)} scenarios passed or are known issues; "
          f"report: {out / 'report.md'} and {out / 'report.html'}")
    for r in results:
        if r.status == "XPASS":
            print(f"  {r.name} passes now: remove its @known-issue line")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
