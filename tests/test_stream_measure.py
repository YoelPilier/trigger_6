# SPDX-License-Identifier: GPL-2.0-only
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import sys
import unittest
from stream_measure import measure, run
from unittest.mock import patch
import vk_bridge


class AdaptiveRelay(unittest.TestCase):
    def test_deadlines(self):
        period = 1/60
        self.assertAlmostEqual(vk_bridge.next_deadline(0, .0004, .002, period), period)
        self.assertAlmostEqual(vk_bridge.next_deadline(0, .5, .6, period), .6 + period)
        self.assertGreaterEqual(vk_bridge.next_deadline(0, .01, .015, period), .01 + .9*period)

    def test_pause_resume(self):
        now = 0.
        writes = []

        def sleep(seconds):
            nonlocal now
            now += seconds

        def capture(fd, buffers):
            if 1 <= now < 2:
                sleep(.1)
                raise BlockingIOError()
            sleep(.002)
            return vk_bridge.RAW

        def submit(fd, data):
            if fd == 1:
                return 1
            sleep(.009)
            writes.append(now)
            return vk_bridge.NV12

        with patch.object(vk_bridge, "os") as device, patch.object(vk_bridge, "time") as clock:
            clock.monotonic.side_effect = lambda: now
            clock.sleep.side_effect = sleep
            device.readv.side_effect = capture
            device.read.return_value = b"V"
            device.write.side_effect = submit
            with redirect_stderr(StringIO()):
                vk_bridge.relay(3, memoryview(bytearray(vk_bridge.RAW)), 60, 3)
            self.assertTrue(110 <= len(writes) <= 122)
            self.assertFalse(any(1.02 < t < 2 for t in writes))
            self.assertGreater(writes[-1], 2.9)
            self.assertGreater(min(b-a for a,b in zip(writes, writes[1:])), .014)
            self.assertEqual(device.read.call_count, len(writes))


class StreamMeasurement(unittest.TestCase):
    def check_run(self, helper, expected):
        output = StringIO()
        with redirect_stdout(output), redirect_stderr(output):
            code = measure([sys.executable, "-c", helper],
                           [sys.executable, "-c", "import time; time.sleep(.12); print('POWER')"])
        self.assertEqual(code, expected, output.getvalue())
        self.assertEqual("POWER" in output.getvalue(), expected == 0)

    def test_live_args(self):
        self.assertEqual(run("/example/encoder", lambda encoder, meter: encoder),
                         ["sudo", "-n", "/example/encoder", "--live"])

    def test_synthetic(self):
        self.check_run("print('Synthetic CPU | 60 frames')", 1)

    def test_early_exit(self):
        self.check_run("print('JPEG_READY', flush=True); print('USB | 1 frame')", 1)

    def test_failure(self):
        self.check_run("print('JPEG_READY', flush=True); exit(1)", 1)

    def test_complete(self):
        self.check_run("import time; print('JPEG_READY', flush=True); time.sleep(.6); print('USB | 10 frames')", 0)


if __name__ == "__main__":
    unittest.main()
