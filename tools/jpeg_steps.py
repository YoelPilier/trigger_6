#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build three fixed test packets. Never opens a device."""
from pathlib import Path
import struct
import subprocess
import sys

from inspect_capture import reference_frame, reference_sessions, restart_info
from jpeg_trial import COLORS, WIDTH, HEIGHT, PIXELS, JPEG_ADDR, CHUNK, RAW_ADDR, require


def build(original, texture):
    reverse = b"".join(bytes(c) * (WIDTH // 8) for c in COLORS[::-1]) * HEIGHT
    image = b"P6\n1920 1080\n255\n" + reverse
    second = subprocess.check_output(["cjpeg", "-baseline", "-quality", "85",
                                      "-sample", "2x2", "-restart", "1B"], input=image)
    third = subprocess.check_output([texture, "--fixture"])
    cursor = JPEG_ADDR
    for seq, jpeg in enumerate((original, second, third), 2):
        interval, markers = restart_info(jpeg)
        require((interval, markers) == ((0, 0) if seq == 2 else (1, 8159)),
                "Unexpected restart interval or marker count")
        rgb = subprocess.check_output(["djpeg"], input=jpeg).split(b"\n", 3)[3]
        require(len(rgb) == PIXELS * 3, "Invalid decoded size")
        colors = COLORS if seq == 2 else COLORS[::-1]
        if seq == 4:
            # The TurboJPEG fixture counts in BGR byte order.
            colors = [tuple(255 if i & mask else 0 for mask in (4, 2, 1)) for i in range(8)]
        for i, color in enumerate(colors):
            offset = (64 * WIDTH + 240 * i + 120) * 3
            require(max(abs(a-b) for a,b in zip(rgb[offset:offset+3], color)) <= 3,
                    "Invalid decoded colors")
        frame = reference_frame(jpeg, seq, WIDTH, RAW_ADDR, RAW_ADDR + PIXELS, command=3)
        require((len(frame) <= CHUNK) == (seq != 4), "Unexpected fragment count")
        require(cursor + len(frame) <= JPEG_ADDR + 1024 ** 2, "JPEG staging area exceeded")
        pieces = list(reference_sessions(frame, cursor))
        for index, (header, payload) in enumerate(pieces):
            require(struct.unpack("<8I", header) ==
                    (0, len(frame), cursor, len(payload), index * CHUNK,
                     int(index + 1 < len(pieces)), 0, 0), "Bad session")
        require(b"".join(p for _, p in pieces) == frame, "Bad fragment chain")
        print(f"seq={seq} addr={cursor:#x} size={len(frame)} fragments={len(pieces)} "
              f"restart={interval} markers={markers}", file=sys.stderr)
        if seq != 2:
            print(f"static const u8 step_{seq}[] = {{")
            for off in range(0, len(frame), 16):
                print("    " + ", ".join(f"0x{x:02x}" for x in frame[off:off+16]) + ",")
            print("};")
        cursor += len(frame)


if __name__ == "__main__":
    build(Path(sys.argv[1]).read_bytes(), sys.argv[2])
