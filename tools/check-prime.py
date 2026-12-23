#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Test importing an empty linear buffer without changing the display."""
import argparse
import ctypes as c
import fcntl
import os
from pathlib import Path
import struct

DRM_IOCTL_PRIME_FD_TO_HANDLE = 0xC00C642E
GBM_BO_USE_RENDERING = 1 << 2
GBM_BO_USE_LINEAR = 1 << 4


def check(args):
    gbm = c.CDLL(args.gbm)
    gbm.gbm_create_device.restype = c.c_void_p
    gbm.gbm_bo_create.restype = c.c_void_p
    dev = gbm.gbm_create_device(os.open(args.render, os.O_RDWR))
    if not dev:
        raise SystemExit("No se pudo abrir la GPU con GBM")
    bo = gbm.gbm_bo_create(c.c_void_p(dev), 1920, 1080,
                           int.from_bytes(b"AR24", "little"),
                           GBM_BO_USE_LINEAR | GBM_BO_USE_RENDERING)
    if not bo:
        raise SystemExit("No se pudo crear el búfer lineal ARGB8888")
    fd = gbm.gbm_bo_get_fd(c.c_void_p(bo))
    if fd < 0:
        raise SystemExit("Falló la exportación desde la GPU")
    for card in Path("/sys/class/drm").glob("card[0-9]*"):
        if not card.name[4:].isdigit():
            continue
        driver = (card / "device/driver").resolve().name
        if driver.startswith("trigger6"):
            target = os.open("/dev/dri/" + card.name, os.O_RDWR)
            data = fcntl.ioctl(target, DRM_IOCTL_PRIME_FD_TO_HANDLE,
                               struct.pack("IIi", 0, 0, fd))
            print(card.name, driver, "PRIME handle", struct.unpack("IIi", data)[0])
            return
    raise SystemExit("No se encontró una tarjeta DRM de Trigger 6")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--render", default="/dev/dri/renderD128")
    parser.add_argument("--gbm", default="libgbm.so.1")
    try:
        check(parser.parse_args())
    except OSError as error:
        raise SystemExit(str(error)) from error
