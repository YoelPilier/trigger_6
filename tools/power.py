#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Measure package energy and Trigger 6 submissions during a local workload."""
import argparse
from pathlib import Path
import subprocess
import time


def read_energy(path):
    try:
        return int(path.read_text())
    except PermissionError:
        return int(subprocess.check_output(["sudo", "cat", str(path)]))


def snapshot(stats, energy):
    value = read_energy(energy)
    stamp = time.monotonic()
    cpu = list(map(int, Path("/proc/stat").read_text().splitlines()[0].split()[1:9]))
    return (stamp, value, sum(cpu), cpu[3] + cpu[4],
            *map(int, stats.read_text().split()))


def measure(stats, zone, seconds):
    energy = zone / "energy_uj"
    maximum = int((zone / "max_energy_range_uj").read_text())
    before = snapshot(stats, energy)
    time.sleep(seconds)
    after = snapshot(stats, energy)
    dt, uj, ticks, idle, frames, partial, size, errors = [
        b - a for a, b in zip(before, after)
    ]
    if uj < 0:
        uj += maximum
    if uj <= 0 or frames < 0 or ticks <= 0:
        raise ValueError("Invalid counters. Check powercap and the USB connection.")
    joules = uj / 1e6
    print(f"{dt:.1f} s | {joules:.2f} J | {joules/dt:.2f} W package | "
          f"CPU {100*(1-idle/ticks):.1f}% | {frames/dt:.1f} frames/s | "
          f"{partial} partial | {size/1e6/dt:.1f} MB/s | {errors} USB errors",
          flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seconds", type=int, default=15, choices=range(1, 121),
                        metavar="1-120")
    parser.add_argument("--compare", action="store_true",
                        help="Measure paused and playing video in two stages")
    args = parser.parse_args()
    devices = list(Path("/sys/bus/usb/drivers").glob("trigger6*/*:*/transfer_stats"))
    zones = [z for z in Path("/sys/class/powercap").glob("*")
             if (z / "name").is_file() and (z / "name").read_text().strip() == "package-0"]
    if len(devices) != 1 or len(zones) != 1:
        raise SystemExit("Requires one Trigger 6 with transfer_stats and a package-0 energy counter.")
    stats, zone = devices[0], zones[0]
    print("package-0 | CPU usage is system-wide | USB rates are submissions")
    if args.compare:
        input("Pausa el vídeo y pulsa Intro. / Pause video and press Enter. ")
        measure(stats, zone, args.seconds)
        input("Reanuda el mismo vídeo y pulsa Intro. / Resume video and press Enter. ")
    measure(stats, zone, args.seconds)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        raise SystemExit(str(exc)) from exc
