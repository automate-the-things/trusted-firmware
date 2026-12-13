# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""The application's micro-ecc level (mk/firmware.mk FW_UECC_OPT, #55) is a
number on every board (make scripts-test).

mk/firmware.mk is included before mk/boot.mk sets UECC_OPT ?= 0: a default
read from UECC_OPT at include time was empty off the 2560, every compile got
-DuECC_OPTIMIZATION_LEVEL= and uECC.c's #if failed. The tests ask make for
the compile commands (make -n), so they need no compiler: a Cortex-M board's
ARCH_CC is given by name, for its PATH check refuses a missing toolchain."""

import os
import re
import subprocess
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)

SCRUB = ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "MAKEOVERRIDES", "BOARD", "CRYPTO", "ETH", "UECC_OPT",
         "FW_UECC_OPT", "SOFT_ID", "APP_DIR")

LEVEL = re.compile(r"-DuECC_OPTIMIZATION_LEVEL=(\S*)")


def levels(*flags):
    if any(f.startswith("BOARD=mps2") for f in flags):
        flags += ("ARCH_CC=arm-none-eabi-gcc",)
    env = {k: v for k, v in os.environ.items() if k not in SCRUB}
    out = subprocess.run(["make", "-n", "-B", "--no-print-directory", "firmware", *flags], cwd=REPO, env=env,
                         capture_output=True, text=True, check=False)
    found = set(LEVEL.findall(out.stdout))
    if not found:
        raise AssertionError("make -n firmware %s: no micro-ecc compile, rc=%d\n%s"
                             % (" ".join(flags), out.returncode, out.stderr[-2000:]))
    return found


class TestFwUeccOpt(unittest.TestCase):
    def test_every_board_compiles_a_numeric_level(self):
        for flags, want in (
                (("BOARD=atmega32u4", "SOFT_ID=p256"), {"0"}),
                (("BOARD=mps2-an505",), {"0"}),
                (("BOARD=atmega2560", "ETH=1", "CRYPTO=auto"), {"0", "2"})):
            with self.subTest(flags=flags):
                got = levels(*flags)
                self.assertTrue(all(v.isdigit() for v in got), got)
                self.assertTrue(got <= want, got)

    def test_uecc_opt_reaches_a_non_2560_application(self):
        self.assertEqual({"1"}, levels("BOARD=mps2-an505", "UECC_OPT=1"))


if __name__ == "__main__":
    unittest.main()
