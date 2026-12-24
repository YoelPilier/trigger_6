#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Estimate Trigger 6 submissions from USB request counts, without root."""

import argparse
from pathlib import Path
import time


def read(path):
    return path.read_text().strip()


def cpu():
    fields = list(map(int, read(Path("/proc/stat")).splitlines()[0].split()[1:9]))
    return sum(fields), fields[3] + fields[4]


def monitor(device, seconds, mode, stop_on_error=False):
    print(f"{device.name} | {read(device / 'product')} | {read(device / 'speed')} Mb/s")
    connectors = list(device.glob("*/drm/card*/card*-HDMI-A-*"))
    if not connectors:
        raise SystemExit("No hay conector DRM. Comprueba la carga de trigger6.")
    for connector in connectors:
        print(connector.name, read(connector / "status"), read(connector / "enabled"))
    stats = next(device.glob("*/transfer_stats"), None)
    timing = next(device.glob("*/update_stats"), None)
    skipped = next(device.glob("*/skipped_frames"), None)
    cursor = next(device.glob("*/cursor_stats"), None)
    if cursor:
        old_cursor = list(map(int, read(cursor).split()))
    if skipped:
        previous_skipped = int(read(skipped))
    if timing:
        old_timing = list(map(int, read(timing).split()))
    if stats:
        previous = list(map(int, read(stats).split()))
        if stop_on_error and previous[3]:
            raise SystemExit(f"El controlador ya registró {previous[3]} errores USB antes del muestreo.")
    elif mode:
        width, height = map(int, mode.lower().split("x"))
        if not (0 < width <= 4096 and 0 < height <= 4096):
            raise SystemExit("Resolución fuera del rango del controlador")
        rows = (0x19000 - 48) // (3 * width)
        requests = 2 * ((height + rows - 1) // rows)
        print("Estimaciones para", mode, "|", requests, "solicitudes por cuadro")
    print("CPU global | solicitudes USB/s |", "envíos del controlador" if stats else
          "estimación de envíos completos", flush=True)
    last = time.monotonic()
    count = int(read(device / "urbnum"))
    total, idle = cpu()
    for _ in range(seconds):
        time.sleep(1)
        now = time.monotonic()
        new_count = int(read(device / "urbnum"))
        new_total, new_idle = cpu()
        rate = (new_count - count) / (now - last)
        busy = 100 * (1 - (new_idle - idle) / max(1, new_total - total))
        line = f"{busy:6.1f} %  | {rate:10.1f}"
        if stats:
            current = list(map(int, read(stats).split()))
            frames, partial, size, errors = [b - a for a, b in zip(previous, current)]
            previous = current
            line += (f"        | {frames/(now-last):.1f} cuadros/s, "
                     f"{partial} parciales, {size/(now-last)/1e6:.1f} MB/s, "
                     f"{errors} errores USB")
        elif mode:
            fps = rate / requests
            line += f"        | {fps:5.1f} cuadros/s, {fps * width * height * 3 / 1e6:.1f} MB/s BGR"
        if skipped:
            current_skipped = int(read(skipped))
            line += f" | {current_skipped - previous_skipped} repetidos omitidos"
            previous_skipped = current_skipped
        if cursor:
            sample = list(map(int, read(cursor).split()))
            uploads, moves, hides, failures = [b-a for a, b in zip(old_cursor, sample)]
            old_cursor = sample
            if uploads or moves or hides or failures:
                line += (f" | cursor {moves} posiciones, {uploads} cargas, "
                         f"{hides} ocultaciones, {failures} errores")
        if timing:
            sample = list(map(int, read(timing).split()))
            n, pixels, wait, convert, update = [b - a for a, b in zip(old_timing, sample)]
            old_timing = sample
            if n:
                ms = n * 1e6
                line += (f" | {pixels/n/1000:.1f} kpx/cuadro, espera USB {wait/ms:.2f} ms, "
                         f"conversión {convert/ms:.2f} ms, total {update/ms:.2f} ms")
        print(line, flush=True)
        if stats and stop_on_error and errors:
            raise SystemExit("Se detectaron errores USB durante la prueba.")
        last, count, total, idle = now, new_count, new_total, new_idle


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seconds", type=int, default=10)
    parser.add_argument("--stop-on-error", action="store_true")
    parser.add_argument("--mode", help="Resolución activa del adaptador, por ejemplo 1920x1080")
    args = parser.parse_args()
    try:
        for vendor in Path("/sys/bus/usb/devices").glob("*/idVendor"):
            dev = vendor.parent
            if read(vendor) == "0711" and read(dev / "idProduct") == "5601":
                monitor(dev, args.seconds, args.mode, args.stop_on_error)
                break
        else:
            raise SystemExit("No se encontró el adaptador 0711:5601")
    except (ValueError, OSError) as error:
        raise SystemExit(str(error)) from error
