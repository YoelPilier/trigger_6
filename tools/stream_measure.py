#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Only report power samples that ran entirely within the USB JPEG stream."""
from pathlib import Path
import subprocess
import sys
import time


def measure(encoder, power):
    with subprocess.Popen(encoder, stdout=subprocess.PIPE, text=True) as process:
        ready = process.stdout.readline().strip()
        if ready != "JPEG_READY":
            print("No se confirmó el primer JPEG. Medición cancelada.", file=sys.stderr)
            return 1
        print("El chip respondió al primer JPEG. Midiendo...", flush=True)
        with subprocess.Popen(power, stdout=subprocess.PIPE, text=True) as meter:
            while meter.poll() is None:
                if process.poll() is not None:
                    meter.terminate()
                    print("El flujo terminó durante la medición. Muestra descartada.", file=sys.stderr)
                    return 1
                time.sleep(0.05)
            sample = meter.stdout.read()
            complete = process.poll() is None and meter.returncode == 0
        result = process.stdout.read().strip()
        if process.wait() or not result.startswith("USB |"):
            print("El compresor no completó la prueba. Muestra descartada.", file=sys.stderr)
            return 1
        print(result)
        if not complete:
            print("Sin muestra válida de potencia para JPEG.", file=sys.stderr)
            return 1
        print(sample, end="")
        return 0


def run(binary, measure_fn=measure):
    return measure_fn(["sudo", "-n", binary, "--live"],
                      [sys.executable, str(Path(__file__).with_name("power.py")), "--seconds", "10"])


if __name__ == "__main__":
    sys.exit(run(sys.argv[1]))
