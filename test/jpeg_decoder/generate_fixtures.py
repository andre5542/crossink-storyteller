"""Regenerate original stripe fixtures with libjpeg-turbo's cjpeg (no book data)."""
import math
import random
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
CJPEG = shutil.which("cjpeg") or "/opt/homebrew/opt/jpeg-turbo/bin/cjpeg"
DJPEG = shutil.which("djpeg") or "/opt/homebrew/opt/jpeg-turbo/bin/djpeg"
LUMA_SCAN = "0: 0 0 0 0; 1 2: 0 0 0 0; 0: 1 63 0 0; 1: 1 63 0 0; 2: 1 63 0 0;"
INTERLEAVED_SCAN = "0 1 2: 0 0 0 0; 0: 1 63 0 0; 1: 1 63 0 0; 2: 1 63 0 0;"

with tempfile.TemporaryDirectory() as temp:
    temp = Path(temp)
    for name, width, height, sample, scan in [
        ("luma-422", 24, 40, "2x1,1x1,1x1", LUMA_SCAN),
        ("luma-420", 24, 40, "2x2,1x1,1x1", LUMA_SCAN),
        ("luma-440", 24, 40, "1x2,1x1,1x1", LUMA_SCAN),
        ("luma-444", 24, 40, "1x1,1x1,1x1", LUMA_SCAN),
        ("luma-422-partial", 25, 41, "2x1,1x1,1x1", LUMA_SCAN),
        ("luma-422-wide", 1432, 80, "2x1,1x1,1x1", LUMA_SCAN),
        ("interleaved-422", 24, 40, "2x1,1x1,1x1", INTERLEAVED_SCAN),
        ("interleaved-420", 24, 40, "2x2,1x1,1x1", INTERLEAVED_SCAN),
        ("baseline-422", 24, 40, "2x1,1x1,1x1", None),
    ]:
        # Constant 8x8 blocks: every decoded row must retain these column values.
        pixels = bytes(v for y in range(height) for x in range(width)
                       for v in [(32, 128, 224)[(x // 8) % 3]] * 3)
        source = temp / "stripes.ppm"
        source.write_bytes(f"P6\n{width} {height}\n255\n".encode() + pixels)
        command = [CJPEG, "-quality", "100", "-sample", sample]
        if scan:
            scans = temp / "scans.txt"
            scans.write_text(scan)
            command += ["-scans", str(scans)]
        command += ["-outfile", str(ROOT / "fixtures" / f"{name}.jpg"), str(source)]
        subprocess.run(command, check=True)

    # Four strong waves in each 8x8 block: large coefficients with zeros between
    # them, which the default Huffman tables give 16-bit codes. The file is longer
    # than the decoder's buffer. The PGM is what djpeg makes of it.
    size, rng = 128, random.Random(1)
    gray = bytearray(size * size)
    for top in range(0, size, 8):
        for left in range(0, size, 8):
            waves = [(rng.randrange(8), rng.randrange(8), rng.choice((-40, 40))) for _ in range(4)]
            for y in range(8):
                for x in range(8):
                    value = 128 + sum(a * math.cos((2 * x + 1) * u * math.pi / 16) *
                                      math.cos((2 * y + 1) * v * math.pi / 16) for u, v, a in waves)
                    gray[(top + y) * size + left + x] = max(0, min(255, round(value)))
    source = temp / "waves.pgm"
    source.write_bytes(f"P5\n{size} {size}\n255\n".encode() + gray)
    jpeg = ROOT / "fixtures" / "long-codes.jpg"
    subprocess.run([CJPEG, "-quality", "90", "-grayscale", "-outfile", str(jpeg), str(source)], check=True)
    subprocess.run([DJPEG, "-grayscale", "-pnm", "-outfile", str(jpeg.with_suffix(".pgm")), str(jpeg)], check=True)
