#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compare USB submission intervals during a temporary Niri/vkcube test."""
import argparse
import json
from pathlib import Path
import statistics
import subprocess
import time


def niri(*args):
    return subprocess.check_output(["niri", "msg", *args], text=True)


def measure(interface, width, height, seconds):
    stats = interface / "transfer_stats"
    direct = stats.exists()
    counter = stats if direct else interface.parent / "urbnum"
    rows = (102400 - 48) // (width * 3)
    requests = 1 if direct else 2 * ((height + rows - 1) // rows)
    stamps = []
    before = list(map(int, counter.read_text().split()))
    timings = interface / "update_stats"
    initial = list(map(int, timings.read_text().split())) if timings.exists() else None
    base = before[0]
    start = time.monotonic()
    while time.monotonic() < start + seconds:
        current = list(map(int, counter.read_text().split()))
        if current[0] - base >= requests:
            stamps.append(time.monotonic())
            base += requests
        time.sleep(.001)
    if initial:
        final = list(map(int, timings.read_text().split()))
        n, pixels, wait, conversion, total = [b - a for a, b in zip(initial, final)]
        if n:
            ms = n * 1e6
            print(f"{pixels/n/1000:.1f} kpx/frame, USB wait {wait/ms:.2f} ms, "
                  f"conversion {conversion/ms:.2f} ms, total {total/ms:.2f} ms")
    if direct:
        frames, partial, size, errors = [b - a for a, b in zip(before, current)]
        if errors:
            raise RuntimeError(f"{errors} USB errors during measurement")
        print(f"{partial}/{frames} partial, {size/1e6:.2f} MB submitted")
    if len(stamps) < 3:
        raise RuntimeError("Insufficient USB activity")
    intervals = [(b - a) * 1000 for a, b in zip(stamps, stamps[1:])]
    elapsed = time.monotonic() - start
    print(f"{width}x{height} | {len(stamps)/elapsed:.1f} frames/s estimated | "
          f"median {statistics.median(intervals):.1f} ms | "
          f"p95 {statistics.quantiles(intervals, n=100, method='inclusive')[94]:.1f} ms | "
          f">25 ms: {sum(t > 25 for t in intervals)}/{len(intervals)}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output")
    parser.add_argument("--compare", action="store_true", help="Temporarily try 720p60")
    args = parser.parse_args()
    connector, = Path("/sys/class/drm").glob("card*-" + args.output)
    interface = connector.resolve().parents[2]
    if not (interface / "driver").resolve().name.startswith("trigger6"):
        raise SystemExit("Not a Trigger 6 output")
    output = json.loads(niri("-j", "outputs"))[args.output]
    mode = output["modes"][output["current_mode"]]
    width, height = mode["width"], mode["height"]
    refresh = mode["refresh_rate"] / 1000
    restore = f"{width}x{height}@{refresh:.3f}"
    counter = interface.parent / "urbnum"
    counter.read_text()
    cube = subprocess.Popen(["vkcube", "--wsi", "wayland", "--width", "600", "--height", "480"])
    changed = False
    try:
        for _ in range(40):
            time.sleep(.1)
            windows = json.loads(niri("-j", "windows"))
            window = next((w for w in windows if w["pid"] == cube.pid), None)
            if window:
                break
        else:
            raise RuntimeError("vkcube window unavailable")
        niri("action", "move-window-to-monitor", "--id", str(window["id"]), args.output)
        time.sleep(2)
        measure(interface, width, height, 6)
        if args.compare:
            changed = True
            niri("output", args.output, "mode", "1280x720@60")
            time.sleep(2)
            current = json.loads(niri("-j", "outputs"))[args.output]
            active = current["modes"][current["current_mode"]]
            if (active["width"], active["height"]) == (1280, 720):
                measure(interface, 1280, 720, 6)
    finally:
        cube.terminate()
        if changed:
            niri("output", args.output, "mode", restore)
        cube.wait(timeout=3)


if __name__ == "__main__":
    main()
