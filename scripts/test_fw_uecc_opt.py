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
         "FW_UECC_OPT", "SOFT_ID", "APP_DIR", "BOOT_TIER", "BOOT_MEASURE", "BOOT_SIG", "BUILD_DIR")

LEVEL = re.compile(r"-DuECC_OPTIMIZATION_LEVEL=(\S*)")
OBJECT = re.compile(r"-o (\S*/micro-ecc/uECC\.o)\b")


def uecc_objects(target, *flags):
    """{uECC.o path: its compile's levels} from make -n -B <target> (the
    recipe's status is not asked: a dry run reaches the compile either way)."""
    env = {k: v for k, v in os.environ.items() if k not in SCRUB}
    out = subprocess.run(["make", "-n", "-B", "--no-print-directory", target, *flags], cwd=REPO, env=env,
                         capture_output=True, text=True, check=False)
    found = {}
    for line in out.stdout.splitlines():
        obj = OBJECT.search(line)
        if obj:
            found.setdefault(obj.group(1), set()).update(LEVEL.findall(line))
    if not found:
        raise AssertionError("make -n %s %s: no uECC.o compile, rc=%d\n%s"
                             % (target, " ".join(flags), out.returncode, out.stderr[-2000:]))
    return found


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
                (("BOARD=mps2-an505",), {"0"})):
            with self.subTest(flags=flags):
                got = levels(*flags)
                self.assertTrue(all(v.isdigit() for v in got), got)
                self.assertTrue(got <= want, got)

    def test_the_mega_application_is_level_2_and_its_boot_level_0(self):
        # The application's uECC.o, and no other level beside it: a Mega image back on the boot's flags fails here.
        app = uecc_objects("firmware", "BOARD=atmega2560", "ETH=1", "CRYPTO=auto")
        self.assertEqual(["build/atmega2560/auto-eth-w5100/src/third_party/micro-ecc/uECC.o"], sorted(app))
        self.assertEqual({"2"}, app["build/atmega2560/auto-eth-w5100/src/third_party/micro-ecc/uECC.o"])
        # tfw-boot's own uECC.o stays at level 0, the 8 KB boot section's (mk/boot.mk UECC_OPT).
        boot = uecc_objects("bootloader", "BOARD=atmega2560", "BOOT_TIER=soft", "BOOT_MEASURE=soft",
                            "BOOT_SIG=p256-soft")
        self.assertEqual({"0"}, set().union(*boot.values()), boot)
        self.assertTrue(all("/boot/" in obj for obj in boot), boot)

    def test_uecc_opt_reaches_a_non_2560_application(self):
        self.assertEqual({"1"}, levels("BOARD=mps2-an505", "UECC_OPT=1"))


if __name__ == "__main__":
    unittest.main()
