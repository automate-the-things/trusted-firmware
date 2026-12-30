# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for the cortex-m-dk-image goal's board guard (make scripts-test). No cross compiler.

MAKE=true runs the guard and turns each sub-make into `true`, so nothing is built.
"""

import os
import subprocess
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def run_goal(board):
    return subprocess.run(
        ["make", "--no-print-directory", "MAKE=true", "cortex-m-dk-image", "BOARD=" + board],
        cwd=ROOT, capture_output=True, text=True, check=False)


class DkImageGuardTest(unittest.TestCase):
    def test_accepts_bench_boards(self):
        for board in ("stm32h573i-dk", "nucleo-h563zi", "frdm-mcxn947", "rp2350-pico2w"):
            r = run_goal(board)
            self.assertEqual(r.returncode, 0, board + ": " + r.stdout + r.stderr)
            self.assertNotIn("is not one of", r.stdout + r.stderr, board)

    def test_refuses_qemu_board(self):
        r = run_goal("mps2-an505")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("BOARD=mps2-an505 is not one of", r.stdout + r.stderr)


if __name__ == "__main__":
    unittest.main()
