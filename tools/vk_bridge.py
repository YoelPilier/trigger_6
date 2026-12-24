# SPDX-License-Identifier: GPL-2.0-only
"""Bounded test relay and unprivileged NixOS display service."""
import errno
import fcntl
import mmap
import os
from pathlib import Path
import signal
import socket
import subprocess
import sys
import time

PIXELS = 1920 * 1080
RAW = PIXELS * 4 + 1
NV12 = PIXELS * 3 // 2


def next_deadline(due, started, captured, period):
    # Keep the phase through scheduler jitter, but never catch up a backlog
    # after an idle read or a missed period.
    if captured - due >= period:
        return captured + period
    return max(due + period, started + period * 0.9)


def relay(fd, view, fps, duration=12, channel=None):
    start = time.monotonic()
    due = start
    count = 0
    timings = [0., 0., 0.]
    intervals = []
    last = None
    while duration is None or (count < duration * fps and time.monotonic() - start < duration):
        delay = due - time.monotonic()
        if delay > 0:
            time.sleep(delay)
        a = time.monotonic()
        try:
            size = os.readv(fd, [view[:RAW]])
        except BlockingIOError:
            continue
        if size != RAW:
            raise RuntimeError("Short DRM snapshot")
        b = time.monotonic()
        due = next_deadline(due, a, b, 1 / fps) if fps == 60 else a + 1 / fps
        if channel is None:
            ready = os.write(1, b"F") == 1 and os.read(1, 1) == b"V"
        else:
            channel.sendall(b"F")
            ready = channel.recv(1) == b"V"
        if not ready:
            raise RuntimeError("Vulkan stopped")
        c = time.monotonic()
        if os.write(fd, view[:NV12]) != NV12:
            raise RuntimeError("Short NV12 frame")
        if duration is None:
            continue  # Never accumulate benchmark samples in the service.
        timings[0] += b-a
        timings[1] += c-b
        done = time.monotonic()
        timings[2] += done-c
        if last is not None:
            intervals.append(1000 * (done-last))
        last = done
        count += 1
        if count == 1:
            print("ACK", file=sys.stderr, flush=True)
    if not count:
        raise RuntimeError("No frames")
    if intervals:
        intervals.sort()
        n = len(intervals)
        p95 = intervals[(95*n-1)//100]
        print(f"ACK interval median {intervals[n//2]:.2f} ms | p95 {p95:.2f} ms | "
              f">25 ms {sum(t > 25 for t in intervals)}/{n}", file=sys.stderr)
    read, gpu, usb = (t*1000/count for t in timings)
    print(f"DRM + wait {read:.2f} ms | GPU + IPC {gpu:.2f} ms | write incl. lock + ACK {usb:.2f} ms",
          file=sys.stderr)


def serve_device(fps, shared, channel, gpu):
    # A modeset or suspend can temporarily remove the active 1080p plane.
    # Leave BGR24 running while the driver reports EAGAIN.
    while gpu.poll() is None:
        try:
            fd = os.open("/dev/trigger6nv12", os.O_RDWR | os.O_CLOEXEC)
        except BlockingIOError:
            time.sleep(2)
            continue
        try:
            with memoryview(shared) as view:
                relay(fd, view, fps, duration=None, channel=channel)
        except BrokenPipeError as exc:
            if exc.errno != errno.EPIPE or gpu.poll() is not None:
                raise
        finally:
            os.close(fd)
        time.sleep(2)
    raise RuntimeError("Vulkan worker exited")


def service(fps):
    if os.geteuid() == 0:
        raise PermissionError("Run the service as trigger6-vk")
    fd = os.memfd_create("trigger6", os.MFD_CLOEXEC | os.MFD_ALLOW_SEALING)
    try:
        os.ftruncate(fd, RAW+3)
        fcntl.fcntl(fd, fcntl.F_ADD_SEALS,
                    fcntl.F_SEAL_GROW | fcntl.F_SEAL_SHRINK | fcntl.F_SEAL_SEAL)
        client, server = socket.socketpair()
        with client, server, mmap.mmap(fd, RAW+3) as shared:
            worker = Path(__file__).resolve().with_name("trigger6-vulkan")
            gpu = subprocess.Popen([worker, "--service"], stdin=fd, stdout=client)
            client.close()
            try:
                server.settimeout(15)
                if server.recv(1) != b"R":
                    raise RuntimeError("Vulkan unavailable, retaining BGR24")
                server.settimeout(1)
                print(f"Vulkan ready, NV12 up to {fps} submissions/s", flush=True)
                serve_device(fps, shared, server, gpu)
            finally:
                server.close()
                try:
                    gpu.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    gpu.kill()
                    gpu.wait()
    finally:
        os.close(fd)


if __name__ == "__main__":
    if sys.argv[1:] in (["--service", "30"], ["--service", "60"]):
        try:
            service(int(sys.argv[2]))
        except (OSError, RuntimeError) as error:
            raise SystemExit(f"NV12 stopped: {error}") from error
        raise SystemExit(0)
    if sys.argv[1:] not in ([], ["30"], ["60"], ["adaptive"]):
        raise SystemExit("Expected 30, 60 or adaptive")
    adaptive = sys.argv[1:] == ["adaptive"]
    fps = 60 if adaptive or sys.argv[1:] == ["60"] else 30
    duration = 42 if adaptive else 12
    signal.alarm(duration + 3)
    seals = fcntl.F_SEAL_GROW | fcntl.F_SEAL_SHRINK
    if fcntl.fcntl(0, fcntl.F_GET_SEALS) & seals != seals or os.fstat(0).st_size != RAW+3:
        raise RuntimeError("Invalid shared buffer")
    with mmap.mmap(0, RAW+3) as shared, memoryview(shared) as view:
        device = os.open("/dev/trigger6-adaptive", os.O_RDWR | os.O_CLOEXEC)
        try:
            relay(device, view, fps, duration)
        finally:
            os.close(device)
