# SPDX-License-Identifier: GPL-2.0-only
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import sys
import unittest
from stream_measure import measure, run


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
