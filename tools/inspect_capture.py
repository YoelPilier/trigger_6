#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Inspect little-endian usbmon PCAPNG from the Trigger 6 reference trace."""
import argparse
from pathlib import Path
import struct
import subprocess


def require(condition, message):
    if not condition:
        raise ValueError(message)


def packets(data):
    pos = 0
    while pos < len(data):
        block, length = struct.unpack_from("<II", data, pos)
        require(length >= 12 and pos + length <= len(data) and length % 4 == 0,
                "Invalid block length")
        end = pos + length
        require(struct.unpack_from("<I", data, end - 4)[0] == length, "Broken block")
        if block == 6:
            size = struct.unpack_from("<I", data, pos + 20)[0]
            require(64 <= size <= length - 32, "Truncated usbmon record")
            yield data[pos + 28:pos + 28 + size]
        pos = end


def frames(data):
    session = None
    pending = bytearray()
    address = total = None
    for packet in packets(data):
        # Submit, bulk OUT endpoint 2, device 3 on bus 2 in this trace.
        if packet[8:14] != b"S\x03\x02\x03\x02\0":
            continue
        payload = packet[64:]
        if session is None:
            session = struct.unpack("<8I", payload)
            continue
        kind, size, dest, length, offset, *_ = session
        session = None
        require(len(payload) == length, "Truncated bulk payload")
        if kind != 0:
            continue
        if not pending:
            address, total = dest, size
        require((dest, size, offset) == (address, total, len(pending)),
                "Invalid fragment address, size or offset")
        pending.extend(payload)
        require(len(pending) <= total, "Overflowing video payload")
        if len(pending) == total:
            yield bytes(pending)
            pending.clear()
    require(not pending and session is None, "Incomplete transfer")


def inspect(path, decoder=None):
    base = None
    full = partial = wire = compressed = 0
    for index, frame in enumerate(frames(path.read_bytes()), 1):
        cmd, size, seq, target, dims, *fields = struct.unpack_from("<12I", frame)
        jpeg = frame[48:]
        require((size, seq, target) == (len(jpeg), index, 6), "Unexpected video header")
        require(jpeg.startswith(b"\xff\xd8") and b"\xff\xc0" in jpeg, "Missing JPEG markers")
        end = jpeg.rfind(b"\xff\xd9") + 2
        require(end > 1 and not any(jpeg[end:]), "Missing JPEG end or nonzero padding")
        h, w = struct.unpack_from(">HH", jpeg, jpeg.index(b"\xff\xc0") + 5)
        if decoder:
            subprocess.run([decoder], input=jpeg[:end], check=True, stdout=subprocess.DEVNULL)
        wire += len(frame)
        compressed += end
        if cmd == 4:
            y, uv, _, fmt = fields[:4]
            pitch = dims & 0xffff
            require(fmt == 13 and w == pitch == dims >> 16 and uv - y == pitch * h,
                    "Unexpected full-frame layout")
            base = y, uv, pitch, h
            full += 1
        else:
            require(cmd == 7 and base is not None, "Missing reference frame")
            y, uv, pitch, height = base
            strides, plane_y, plane_uv, _, fmt = fields[:5]
            row, col = divmod(plane_y - y, pitch)
            require(fmt == 13 and (dims & 0xffff, dims >> 16) == (w, h)
                    and strides == (pitch << 16 | pitch)
                    and 0 <= row and row + h <= height and col + w <= pitch
                    and plane_uv - uv == row // 2 * pitch + col, "Invalid partial layout")
            print(f"#{seq}: {w}x{h} at ({col},{row})")
            partial += 1
    print(f"full={full} partial={partial} JPEG={compressed} video_payload={wire}")
    return full, partial


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path, nargs="?", default=Path("captures/mctt6.pcapng"))
    parser.add_argument("--decoder", help="Optional path to djpeg")
    opts = parser.parse_args()
    inspect(opts.capture, opts.decoder)
