#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Isolated T6 cursor overlay test. No bulk transfers or DRM changes."""
import argparse
import ctypes
import fcntl
from pathlib import Path
import signal
import struct
import time

SLOT = 5
HEADER = bytes.fromhex("0100400040000001")


def sprite():
    # Achromatic so the unknown red/blue order is irrelevant.
    pixels = bytearray(64 * 64 * 4)
    for y in range(48):
        for x in range(48):
            d = min(abs(x - 23), abs(y - 23))
            if d <= 4:
                i = (y * 64 + x) * 4
                pixels[i:i+4] = (b'\xff' * 4 if d <= 2 else b'\0\0\0\xff')
    return HEADER + pixels


def animate(send, sleep=time.sleep):
    data = sprite()
    for offset in range(0, len(data), 512):
        send(0x10, SLOT, offset, data[offset:offset+512])
    try:
        send(5, SLOT, 1)
        for i in range(180):
            send(4, 320 + 8 * min(i, 180-i), 360)
            sleep(1 / 60)
    finally:
        send(5, SLOT, 0)


def run(usb, hide):
    def control(req, value, index, data=b'', read=False):
        buf = ctypes.create_string_buffer(data, len(data)) if data else None
        arg = bytearray(struct.pack('@BBHHHIP', 0xc0 if read else 0x40, req,
                                    value, index, len(data), 750,
                                    ctypes.addressof(buf) if buf else 0))
        if fcntl.ioctl(usb, 0xc0185500, arg, True) != len(data):
            raise RuntimeError("Transferencia de control incompleta")
        return buf.raw if buf else None

    if usb.read(18)[8:14] != bytes.fromhex('110701561010'):
        raise RuntimeError("Se requiere 0711:5601 rev. 1010")
    if hide:
        control(5, SLOT, 0)
        return
    if [control(0x87, n, 0, b'\0', True) for n in (0, 1)] != [b'\1', b'\0']:
        raise RuntimeError("Se requiere la salida 0 como única salida conectada")
    animate(control)


def live(hide):
    if struct.calcsize('@BBHHHIP') != 24:
        raise RuntimeError("Se requiere Linux de 64 bits")
    devices = [p.parent for p in Path('/sys/bus/usb/devices').glob('*/idVendor')
               if p.read_text().strip() == '0711' and
               (p.parent / 'idProduct').read_text().strip() == '5601']
    if len(devices) != 1:
        raise RuntimeError("Se requiere un único 0711:5601")
    dev, = devices
    intf = Path(str(dev) + ':1.0')
    if (intf / 'cursor_stats').exists():
        raise RuntimeError("El controlador DRM ya gestiona la ranura de cursor")
    stats = intf / 'transfer_stats'
    if not hide:
        enabled = list(intf.glob('drm/card*/card*-HDMI-A-*/enabled'))
        if len(enabled) != 1 or enabled[0].read_text().strip() != 'enabled':
            raise RuntimeError("Salida inactiva")
        before = list(map(int, stats.read_text().split()))
        if not before[0] or before[3]:
            raise RuntimeError("Comprueba el estado USB con tools/monitor.py")
    bus, addr = (int((dev / k).read_text()) for k in ('busnum', 'devnum'))
    with open(f'/dev/bus/usb/{bus:03}/{addr:03}', 'r+b', buffering=0) as usb:
        run(usb, hide)
    if not hide:
        after = list(map(int, stats.read_text().split()))
        print(f"180 posiciones. Envíos del escritorio durante la prueba: {after[0]-before[0]}. "
              f"Errores nuevos del controlador: {after[3]-before[3]}.")
    print("Orden de ocultación completada.")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--live', action='store_true')
    modes.add_argument('--hide', action='store_true')
    args = parser.parse_args()
    if args.live or args.hide:
        for sig in (signal.SIGTERM, signal.SIGHUP):
            signal.signal(sig, signal.default_int_handler)
        try:
            live(args.hide)
        except (KeyboardInterrupt, RuntimeError, OSError) as exc:
            raise SystemExit(f"Prueba interrumpida. {exc!r}") from exc
    else:
        calls = []
        animate(lambda *args: calls.append(args), lambda delay: None)
        print(f"Simulación sin USB. {len(sprite())} bytes, {len(calls)} controles.")
