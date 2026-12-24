#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compare Trigger 6 vendor IN replies with the repository trace. Linux x86-64/arm64."""
import ctypes as ct
import fcntl
from pathlib import Path
import platform
import struct

# request, value, index, response length. Only control IN, no interface claim.
QUERIES = {
    "ram_88": (0x88, 0, 0, 1),
    "display_b1": (0xb1, 0, 0, 132),
    "version_b0_1": (0xb0, 0, 1, 4),
    "version_b0_2": (0xb0, 0, 2, 4),
    "output0": (0x87, 0, 0, 1),
    "output1": (0x87, 1, 0, 1),
}


def report(name, data):
    if name == "display_b1":
        print(f"{name} id={data[:4].hex()} flags={data[68:84].hex()}")
    else:
        print(f"{name}={data.hex()}")


def live():
    if platform.machine() not in ("x86_64", "aarch64") or struct.calcsize("@BBHHHIP") != 24:
        raise SystemExit("Requires Linux x86_64 or aarch64 with 64-bit Python")
    devices = [p.parent for p in Path("/sys/bus/usb/devices").glob("*/idVendor")
               if p.read_text().strip() == "0711" and
               (p.parent / "idProduct").read_text().strip() == "5601"]
    if len(devices) != 1:
        raise SystemExit("Expected exactly one 0711:5601")
    dev = devices[0]
    bus, addr = (int((dev / field).read_text()) for field in ("busnum", "devnum"))
    # usbfs requires a writable fd for USBDEVFS_CONTROL, even for IN requests.
    with open(f"/dev/bus/usb/{bus:03}/{addr:03}", "r+b", buffering=0) as usb:
        desc = usb.read(18)
        if len(desc) != 18 or desc[8:12] != bytes.fromhex("11070156"):
            raise SystemExit("Unexpected USB device")
        print(f"0711:5601 bcdDevice={int.from_bytes(desc[12:14], 'little'):04x}")
        for name, (req, value, index, length) in QUERIES.items():
            buf = ct.create_string_buffer(length)
            ctrl = bytearray(struct.pack("@BBHHHIP", 0xc0, req, value, index, length,
                                         1000, ct.addressof(buf)))
            try:
                size = fcntl.ioctl(usb, 0xc0185500, ctrl, True)
            except OSError as exc:
                print(name, exc)
                continue
            if size == length:
                report(name, buf.raw)
            else:
                print(f"{name} short reply {size}/{length}")


def reference():
    from inspect_capture import packets
    pending, replies = {}, {}
    keys = {struct.pack("<BBHHH", 0xc0, *q): name for name, q in QUERIES.items()}
    for p in packets(Path("captures/mctt6.pcapng").read_bytes()):
        if p[9:14] != b"\x02\x80\x03\x02\x00":
            continue
        if p[8] == ord("S") and p[40:48] in keys:
            pending[p[:8]] = keys[p[40:48]]
        elif p[8] == ord("C") and p[:8] in pending:
            name = pending.pop(p[:8])
            if len(p[64:]) != QUERIES[name][-1] or p[28:32] != bytes(4):
                raise ValueError(name)
            replies[name] = p[64:]
    for name in QUERIES:
        report(name, replies[name])


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--live", action="store_true", help="Query hardware instead of capture")
    args = parser.parse_args()
    try:
        live() if args.live else reference()
    except OSError as exc:
        raise SystemExit(str(exc)) from exc
