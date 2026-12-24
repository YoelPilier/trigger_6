# SPDX-License-Identifier: GPL-2.0-only
import importlib.util
from pathlib import Path
import sys

from inspect_capture import reference_frame, reference_sessions
import struct
import subprocess

root = Path(sys.argv[1])
spec = importlib.util.spec_from_file_location("trial", root / "jpeg_trial.py")
trial = importlib.util.module_from_spec(spec)
spec.loader.exec_module(trial)
jpeg = (root / "bars.jpg").read_bytes()
frame = trial.test_frame(jpeg)
raw = trial.green_frame()
expected = reference_frame(jpeg, 2, 1920, 48, 48 + 1920 * 1080, command=3)
assert frame == expected
assert list(trial.transfers(frame, trial.JPEG_ADDR)) == list(
    reference_sessions(expected, trial.JPEG_ADDR))
assert len(list(trial.transfers(raw, trial.RAW_ADDR))) == 64
assert trial.RAW_ADDR + len(raw) <= trial.JPEG_ADDR
pixels = (root / "decoded.ppm").read_bytes().split(b"\n", 3)[3]
for i, color in enumerate(trial.COLORS):
    start = (540 * 1920 + 240 * i + 120) * 3
    assert len(pixels) == 1920 * 1080 * 3
    assert max(abs(a-b) for a,b in zip(pixels[start:start+3], color)) <= 3
for invalid in (b"bad", jpeg[:-1], jpeg[:-2] + bytes(trial.CHUNK) + jpeg[-2:]):
    try:
        trial.test_frame(invalid)
    except ValueError:
        pass
    else:
        raise AssertionError("Accepted invalid or oversized JPEG")

# Exercise the 0.2.12 ring wrap and the DRI marker expected by the kernel.
if len(sys.argv) == 3:
    encoded = subprocess.check_output([sys.argv[2], "--fixture"])
    assert trial.CHUNK < len(encoded) < 1024 * 1024 - 2048
    assert encoded[609:615] == bytes.fromhex("ffdd00040001")
    cursor = wraps = 0
    for index in range(360):
        y = 0x900030
        assert trial.JPEG_ADDR + 1024**2 <= y
        assert y + trial.PIXELS * 3 // 2 <= trial.LIMIT
        packet = reference_frame(encoded, index + 2, 1920, y, y + 1920 * 1080, command=3)
        if cursor + len(packet) > 1024**2:
            cursor = 0
            wraps += 1
        address = trial.JPEG_ADDR + cursor
        cursor += len(packet)
        assert address + len(packet) <= trial.JPEG_ADDR + 1024**2
        rebuilt = bytearray()
        for session, data in reference_sessions(packet, address):
            kind, total, addr, count, offset, more, _, _ = struct.unpack("<8I", session)
            assert (kind, total, addr, count, offset) == (0, len(packet), address, len(data), len(rebuilt))
            rebuilt.extend(data)
            assert more == (len(rebuilt) < total)
        assert rebuilt == packet and rebuilt[48:48 + len(encoded)] == encoded
    assert wraps > 0
    ppm = subprocess.check_output(["djpeg"], input=rebuilt[48:48 + len(encoded)])
    pixels = ppm.split(b"\n", 3)[3]
    assert len(pixels) == trial.PIXELS * 3
    for i in range(8):
        start = (64 * trial.WIDTH + 240 * i + 120) * 3
        expected_rgb = [255 if i & mask else 0 for mask in (4, 2, 1)]
        assert max(abs(a-b) for a, b in zip(pixels[start:start+3], expected_rgb)) <= 3
    print(f"TurboJPEG BGR, 8 RGB swatches, {len(encoded)} bytes, {len(packet) // trial.CHUNK + 1} fragments")
