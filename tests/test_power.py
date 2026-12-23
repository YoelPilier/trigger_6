# SPDX-License-Identifier: GPL-2.0-only
import contextlib
import io
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import power


class PowerTest(unittest.TestCase):
    def test_package_energy(self):
        for begin, end in [(1000000, 7000000), (8000000, 4000000)]:
            with self.subTest(begin=begin), TemporaryDirectory() as temp:
                zone = Path(temp)
                (zone / "max_energy_range_uj").write_text("10000000")
                samples = [(0, begin, 100, 50, 20, 1, 0, 0),
                           (2, end, 200, 125, 80, 2, 10000000, 0)]
                output = io.StringIO()
                with patch.object(power, "snapshot", side_effect=samples), \
                        patch("time.sleep"), contextlib.redirect_stdout(output):
                    power.measure(None, zone, 2)
                self.assertIn("6.00 J | 3.00 W package", output.getvalue())
                self.assertIn("CPU 25.0% | 30.0 frames/s", output.getvalue())


if __name__ == "__main__":
    unittest.main()
