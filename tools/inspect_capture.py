#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Inspect little-endian usbmon PCAPNG from the Trigger 6 reference trace."""
import argparse
from collections import Counter
import gzip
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


def reference_sessions(frame, address):
    """Offline reconstruction for the JPEG capture only. No USB I/O."""
    for offset in range(0, len(frame), 0x19000):
        chunk = frame[offset:offset + 0x19000]
        more = offset + len(chunk) < len(frame)
        yield struct.pack("<8I", 0, len(frame), address, len(chunk), offset,
                          int(more), 0, 0), chunk


def reference_frame(jpeg, seq, pitch, y, uv, region=None, command=4):
    # Session header + padded video packet occupies whole KiB in this trace.
    size = ((32 + 48 + len(jpeg) + 1023) // 1024 + 1) * 1024 - 32 - 48
    strides = pitch | (pitch << 16)
    if region is None:
        words = (command, size, seq, 6, strides, y, uv, 0, 13, 0, 0, 0)
    else:
        x, row, w, h = region
        words = (7, size, seq, 6, w | (h << 16), strides,
                 y + row * pitch + x, uv + (row // 2) * pitch + x, 0, 13, 0, 0)
    return struct.pack("<12I", *words) + jpeg.ljust(size, b"\0")


def frames(data):
    session = None
    pending = bytearray()
    captured = []
    cursor = 0x03000000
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
        if kind == 0:
            captured.append((struct.pack("<8I", *session), payload))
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
            frame = bytes(pending)
            require(captured == list(reference_sessions(frame, cursor)),
                    f"JPEG session mismatch at {cursor:#x}")
            cursor += len(frame)
            captured.clear()
            yield frame
            pending.clear()
    require(not pending and session is None, "Incomplete transfer")


def inspect(path, decoder=None):
    base = None
    full = partial = wire = compressed = fragments = 0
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
        fragments += (len(frame) + 0x18fff) // 0x19000
        region = None
        if cmd == 4:
            y, uv, _, fmt = fields[:4]
            pitch = dims & 0xffff
            require(fmt == 13 and w == pitch == dims >> 16 and uv - y == pitch * h,
                    "Unexpected full-frame layout")
            # Three rotating Y plane addresses observed in this recording.
            require(y == (0x17ffe30, 0x1fffd90, 0x27ffcf0)[full % 3],
                    "Unexpected JPEG buffer rotation")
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
            region = col, row, w, h
            partial += 1
        require(reference_frame(jpeg[:end], index, pitch, y, uv, region) == frame,
                f"Reconstructed JPEG packet differs at frame {index}")
    print(f"full={full} partial={partial} JPEG={compressed} video_payload={wire} fragments={fragments}")
    return full, partial


def restart_info(jpeg):
    """Check restart sequence in a single-scan baseline JPEG."""
    import re
    pos = 2
    interval = 0
    while pos + 4 <= len(jpeg):
        require(jpeg[pos] == 0xff, "Invalid marker")
        kind = jpeg[pos + 1]
        size = int.from_bytes(jpeg[pos + 2:pos + 4], "big")
        require(2 <= size <= len(jpeg) - pos - 2, "Invalid segment length")
        if kind == 0xdd:
            require(size == 4, "Bad DRI length")
            interval = int.from_bytes(jpeg[pos + 4:pos + 6], "big")
        pos += size + 2
        if kind == 0xda:
            break
    else:
        raise ValueError("Missing scan")
    markers = re.findall(rb"\xff([\xd0-\xd7])", jpeg[pos:])
    require(all(m[0] == 0xd0 + (i % 8) for i, m in enumerate(markers)),
            "Out-of-order restart marker")
    return interval, len(markers)


def timeline(data, decoder=None):
    """Group video by enabled outputs, never infer routing from fragment flags."""
    restarts = Counter()
    submitted, replies = set(), set()
    raw_nv12 = []
    armed, in_submits, starts = {}, {}, {}
    counts = Counter()
    sizes = Counter()
    reproduced = Counter()
    bases = {}
    matched = set()
    active = {}
    sessions = {}
    pending = {}
    descriptors = set()
    for p in packets(data):
        key = struct.unpack_from("<H", p, 12)[0], p[11]
        if p[9] == 2:
            if p[8] == ord("S") and p[40:44] == b"\x80\x06\x00\x01":
                descriptors.add((key, p[:8]))
            elif p[8] == ord("C") and (key, p[:8]) in descriptors:
                descriptors.discard((key, p[:8]))
                if p[72:76] == b"\x11\x07\x01\x56":
                    matched.add(key)
                    active.setdefault(key, set())
            elif key in matched and p[8] == ord("S") and p[40:42] == b"\x40\x03":
                output, enabled = struct.unpack_from("<HH", p, 42)
                if enabled:
                    active[key].add(output)
                else:
                    active[key].discard(output)
            continue
        seconds, usec = struct.unpack_from("<qI", p, 16)
        stamp = seconds * 1000000 + usec
        if key in matched and p[8:11] == b"S\x01\x83":
            in_submits[key, p[:8]] = stamp
        if key in matched and p[8:11] == b"C\x01\x83":
            submitted_at = in_submits.pop((key, p[:8]), None)
            if len(p) == 128 and p[64] == 4:
                event = key, struct.unpack_from("<I", p, 76)[0]
                replies.add(event)
                if submitted_at is not None:
                    armed[event] = submitted_at
        if key not in matched or p[8:11] != b"S\x03\x02":
            continue
        payload = p[64:]
        if key not in sessions:
            require(len(payload) == 32, "Missing session header")
            sessions[key] = struct.unpack("<8I", payload)
            continue
        kind, total, addr, length, offset, more, _, _ = sessions.pop(key)
        require(len(payload) == length, "Truncated USB payload")
        if kind != 0:
            continue
        if not offset:
            require(key not in pending, "Overlapping video sessions")
            starts[key] = stamp
            pending[key] = addr, total, tuple(sorted(active[key])), bytearray()
        require(key in pending, "Missing initial fragment")
        dest, size, outputs, buf = pending[key]
        require((dest, size, len(buf)) == (addr, total, offset), "Fragment mismatch")
        buf.extend(payload)
        require(len(buf) <= total and more == int(len(buf) < total), "Bad fragment flag")
        if more:
            continue
        del pending[key]
        require(len(buf) >= 48, "Short video header")
        cmd, _, seq, _, dims, *fields = struct.unpack_from("<12I", buf)
        fmt = fields[4 if cmd == 7 else 3]
        if fmt == 6 and cmd in (3, 4):
            pitch = dims & 0xffff
            y, uv = fields[:2]
            require(pitch and dims >> 16 == pitch and uv > y and
                    (uv-y) % pitch == 0, "Invalid NV12 plane layout")
            height = (uv-y) // pitch
            require(height % 2 == 0 and y == dest + 48 and
                    len(buf) == 48 + pitch * height * 3 // 2, "Bad NV12 size")
            expected = struct.pack("<12I", cmd, len(buf)-48, seq, 6, dims,
                                   y, uv, y, 6, 0, 0, 0)
            require(buf[:48] == expected, "Unexpected NV12 header")
            raw_nv12.append((key, seq, dest, pitch, height, starts[key]))
        if fmt == 13:
            require(cmd in (3, 4, 7) and buf[48:50] == b"\xff\xd8", "Invalid JPEG")
            end = buf.rfind(b"\xff\xd9") + 2
            require(end > 49, "Missing JPEG end")
            jpeg = bytes(buf[48:end])
            submitted.add((key, seq))
            interval, markers = restart_info(jpeg)
            restarts[interval] += 1
            if decoder:
                subprocess.run([decoder], input=jpeg, check=True, stdout=subprocess.DEVNULL)
            region = None
            if cmd != 7:
                y, uv = fields[:2]
                pitch = dims & 0xffff
                bases[key] = y, uv, pitch
            elif key in bases:
                y, uv, pitch = bases[key]
                require(pitch, "Invalid reference pitch")
                row, x = divmod(fields[1] - y, pitch)
                region = x, row, dims & 0xffff, dims >> 16
        label = "+".join(map(str, outputs)) or "unknown"
        group = key, label, cmd, fmt
        if fmt == 13 and (cmd != 7 or region is not None):
            expected = reference_frame(jpeg, seq, pitch, y, uv, region, command=cmd)
            reproduced[group] += int(expected == buf)
        counts[group] += 1
        sizes[group] += total
    require(counts and not sessions and not pending, "No video or incomplete transfer")
    print(f"DRI={dict(restarts)} JPEG_interrupts={len(submitted & replies)}/{len(submitted)}")
    for key, seq, dest, pitch, height, start in raw_nv12:
        lead = start - armed[key, seq] if (key, seq) in armed else None
        print(f"NV12 seq={seq} base={dest:#x} pitch={pitch} height={height} "
              f"reply={int((key, seq) in replies)} IN_lead_us={lead}")
    for (device, label, cmd, fmt), count in sorted(counts.items()):
        size = sizes[device, label, cmd, fmt]
        same = reproduced[device, label, cmd, fmt]
        suffix = f" reconstructed={same}" if fmt == 13 else ""
        print(f"usb={device[0]}:{device[1]} enabled={label} cmd={cmd} "
              f"fmt={fmt} packets={count} bytes={size}{suffix}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path, nargs="?", default=Path("captures/mctt6.pcapng"))
    parser.add_argument("--decoder", help="Optional path to djpeg")
    parser.add_argument("--timeline", action="store_true",
                        help="Group usbmon JPEG and raw sessions by enabled outputs")
    opts = parser.parse_args()
    if opts.timeline:
        opener = gzip.open if opts.capture.suffix == ".gz" else open
        with opener(opts.capture, "rb") as source:
            timeline(source.read(), opts.decoder)
    else:
        inspect(opts.capture, opts.decoder)
