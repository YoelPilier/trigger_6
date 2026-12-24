#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Keep GPU access unprivileged. Never store desktop frames."""
import fcntl
import os
import socket
from pathlib import Path
import subprocess as sp
import sys
import time


def stop(proc):
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=2)
        except sp.TimeoutExpired:
            proc.kill()
            proc.wait()


def compare(package, stats, fps):
    fd = os.memfd_create("trigger6", os.MFD_ALLOW_SEALING | os.MFD_CLOEXEC)
    try:
        os.ftruncate(fd, 1920*1080*4+4)
        fcntl.fcntl(fd, fcntl.F_ADD_SEALS, fcntl.F_SEAL_GROW | fcntl.F_SEAL_SHRINK | fcntl.F_SEAL_SEAL)
        client, server = socket.socketpair()
        with client, server:
            measure(package, stats, fd, client, server, fps)
    finally:
        os.close(fd)


def measure(package, stats, fd, client, server, fps):
    snapshots = stats.with_name("snapshot_stats")
    initial = list(map(int, snapshots.read_text().split()))
    times = stats.with_name("jpeg_times")
    times_before = list(map(int, times.read_text().split()))
    before = list(map(int, stats.read_text().split()))
    gpu = sp.Popen([package / "bin/trigger6-vulkan", "--filter"],
                   stdin=fd, stdout=client, stderr=sp.PIPE, text=False)
    try:
        for line in gpu.stderr:
            if line == b"READY\n":
                break
            sys.stderr.buffer.write(line)
        else:
            raise SystemExit("Vulkan falló antes de abrir el adaptador.")
        helper = sp.Popen(["sudo", "-n", package / "bin/trigger6-bridge", str(fps)],
                          stdin=fd, stdout=server, stderr=sp.PIPE)
        client.close()
        server.close()
        try:
            if helper.stderr.readline() != b"ACK\n":
                sys.stderr.buffer.write(helper.stderr.read())
                raise SystemExit("Falta la primera respuesta NV12.")
            phases = [("Vídeo", 0)]
            if fps == "adaptive":
                phases += [("Pausa el vídeo y deja quieto el ratón", 4),
                           ("Reanuda el vídeo", 4)]
            skipped = stats.with_name("skipped_frames")
            for label, delay in phases:
                print(label, flush=True)
                if delay:
                    print(f"La medición empieza en {delay} s.", flush=True)
                    time.sleep(delay)
                if helper.poll() is not None:
                    raise SystemExit("El flujo NV12 se interrumpió.")
                previous = int(skipped.read_text())
                print("NV12 confirmado. Midiendo 10 s.", flush=True)
                power = sp.Popen([sys.executable, "tools/power.py", "--seconds", "10"])
                try:
                    while power.poll() is None:
                        if helper.poll() is not None:
                            raise SystemExit("Prueba interrumpida. Medición descartada.")
                        time.sleep(0.1)
                    if power.returncode:
                        raise SystemExit("Falló la medición NV12.")
                finally:
                    stop(power)
                print(f"Actualizaciones idénticas omitidas: {int(skipped.read_text())-previous}", flush=True)
            if helper.wait(timeout=6):
                raise SystemExit("Falló el envío NV12.")
        finally:
            stop(helper)
            sys.stderr.buffer.write(helper.stderr.read())
        if gpu.wait(timeout=3):
            raise SystemExit("Falló el conversor.")
    finally:
        stop(gpu)
        sys.stderr.buffer.write(gpu.stderr.read())
        frames, imports, ns = [a-b for a, b in zip(map(int, snapshots.read_text().split()), initial)]
        if frames:
            print(f"DRM {frames} actualizaciones, {imports} importadas por DMA-BUF, copia {ns/frames/1e6:.2f} ms")
        sent, replies, restored = [a-b for a, b in zip(map(int, stats.read_text().split()), before)]
        submit, _, lock = [a-b for a, b in zip(map(int, times.read_text().split()), times_before)]
        if replies:
            print(f"Espera de bloqueo {lock/replies/1e6:.2f} ms | preparación USB + respuesta {submit/replies/1e6:.2f} ms")
        print(f"NV12 enviados {sent}, respuestas {replies}, restauraciones BGR24 {restored}")
    if not sent or sent != replies or restored != 1:
        raise SystemExit("Contadores NV12 inesperados.")


if __name__ == "__main__":
    if sys.argv[3:] not in ([], ["30"], ["60"], ["adaptive"]):
        raise SystemExit("Expected 30, 60 or adaptive")
    compare(Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3] if len(sys.argv) > 3 else "30")
