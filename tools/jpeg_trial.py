#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Offline validation of the 1080p JPEG test pattern. No device access."""
import argparse
from pathlib import Path
import struct
import sys

WIDTH, HEIGHT = 1920, 1080
PITCH = WIDTH * 3
PIXELS = WIDTH * HEIGHT
RAW_ADDR = 0x30
JPEG_ADDR = 8 * 1024 * 1024
LIMIT = 16 * 1024 * 1024
CHUNK = 0x19000
COLORS = [(255, 255, 255), (255, 255, 0), (0, 255, 255), (0, 255, 0),
          (255, 0, 255), (255, 0, 0), (0, 0, 255), (0, 0, 0)]


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def pattern():
    row = b"".join(bytes(color) * (WIDTH // len(COLORS)) for color in COLORS)
    return row * HEIGHT


def test_frame(jpeg):
    require(jpeg.startswith(b"\xff\xd8") and jpeg.endswith(b"\xff\xd9"), "Bad JPEG")
    pos = jpeg.index(b"\xff\xc0")
    sof = struct.unpack_from(">HBHH10B", jpeg, pos + 2)
    require(sof == (17, 8, HEIGHT, WIDTH, 3, 1, 34, 0, 2, 17, 1, 3, 17, 1),
            "Expected baseline 1920x1080 4:2:0")
    size = ((80 + len(jpeg) + 1023) // 1024 + 1) * 1024 - 80
    require(48 + size <= CHUNK and JPEG_ADDR + 48 + size <= LIMIT, "Trial too large")
    require(RAW_ADDR + 48 + PIXELS * 3 <= JPEG_ADDR, "Overlapping buffers")
    return struct.pack("<12I", 3, size, 2, 6, WIDTH | WIDTH << 16, RAW_ADDR,
                       RAW_ADDR + PIXELS, 0, 13, 0, 0, 0) + jpeg.ljust(size, b"\0")


def green_frame():
    return struct.pack("<12I", 3, 48 + PIXELS * 3, 1, 9, PITCH,
                       RAW_ADDR + 48, RAW_ADDR + 48, 0, 9, 0, 0, 0) + b"\0\xb0\0" * PIXELS


def transfers(frame, address):
    # Mirror the working driver's 17-row strips for BGR. JPEG fits one transfer.
    offset = 0
    while offset < len(frame):
        limit = CHUNK if address == JPEG_ADDR else 17 * PITCH + (48 if offset == 0 else 0)
        chunk = frame[offset:offset + limit]
        yield struct.pack("<8I", 0, len(frame), address, len(chunk), offset, 0, 0, 0), chunk
        offset += len(chunk)


def check(frame, address):
    offset = 0
    for session, data in transfers(frame, address):
        require(0 < len(data) <= CHUNK and
                struct.unpack("<8I", session) == (0, len(frame), address, len(data),
                                                  offset, 0, 0, 0), "Bad fragment")
        require(frame[offset:offset + len(data)] == data, "Bad data")
        offset += len(data)
    require(offset == len(frame) and address + offset <= LIMIT, "Invalid extent")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ppm", action="store_true")
    parser.add_argument("--header", action="store_true", help="Emit the kernel trial fixture")
    args = parser.parse_args()
    if args.ppm:
        sys.stdout.buffer.write(b"P6\n1920 1080\n255\n" + pattern())
        sys.exit()
    raw = green_frame()
    jpeg = test_frame(Path(__file__).with_name("bars.jpg").read_bytes())
    check(raw, RAW_ADDR)
    check(jpeg, JPEG_ADDR)
    if args.header:
        print(f"#define TRIGGER6_JPEG_ADDRESS {JPEG_ADDR}U")
        print("static const u8 trigger6_bars[] = {")
        for offset in range(0, len(jpeg), 16):
            print("    " + ", ".join(f"0x{x:02x}" for x in jpeg[offset:offset+16]) + ",")
        print("};")
        sys.exit()
    print(f"BGR24={len(raw)} JPEG={len(jpeg)} bytes", flush=True)
