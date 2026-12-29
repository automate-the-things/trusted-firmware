# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Pins TFW_APP_STATIC_CHECK (include/tfw/app.h): an application that needs a
capability the image lacks, or more update slots than the board has, is a
compile error with its own message, not a device that boots firmware-only.

Each case compiles a two-line file with the host cc against include/, with
the feature gate given on the command line (-D), as config.h allows. The slot
count is the one each board's own application flags carry (make
app-header-sets)."""

import os
import shutil
import subprocess
import tempfile
import unittest

_CC = shutil.which("cc")
_MAKE = shutil.which("make")
_REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_INCLUDE = os.path.join(_REPO, "include")

_LACKS = "lacks a capability"
_SLOTS = "fewer update slots"


def _check(caps, ota, *defs):
    with tempfile.TemporaryDirectory() as d:
        src = os.path.join(d, "t.c")
        with open(src, "w") as f:
            f.write('#include "tfw/app.h"\nTFW_APP_STATIC_CHECK(%s, %s);\n' % (caps, ota))
        r = subprocess.run([_CC, "-std=c11", "-fsyntax-only", "-I" + _INCLUDE, *defs, src],
                           capture_output=True, text=True)
    return r.returncode, r.stderr


def _slot_flags(board, *variables):
    """The -DTFW_OTA_SLOTS flags mk/firmware.mk gives board's application."""
    env = {k: v for k, v in os.environ.items()
           if k not in ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "APP_DIR", "BOOT_AB")}
    r = subprocess.run([_MAKE, "--no-print-directory", "-s", "-C", _REPO,
                        "app-header-sets", "BOARD=" + board, *variables],
                       env=env, capture_output=True, text=True, check=True)
    fw = next(l for l in r.stdout.splitlines() if l.startswith("fw: "))
    return [f for f in fw.split() if f.startswith("-DTFW_OTA_SLOTS=")]


@unittest.skipIf(_CC is None or _MAKE is None, "no host cc or make to compile the check")
class StaticCheck(unittest.TestCase):
    def test_a_capability_the_image_has_compiles(self):
        rc, err = _check("TFW_APP_CAP(TFW_CAPBIT_GPIO)", "TFW_APP_OTA_SINGLE")
        self.assertEqual(rc, 0, err)

    def test_a_capability_gated_off_is_a_compile_error(self):
        rc, err = _check("TFW_APP_CAP(TFW_CAPBIT_I2C)", "TFW_APP_OTA_NONE",
                         "-DTFW_FEATURE_I2C=0")
        self.assertNotEqual(rc, 0)
        self.assertIn(_LACKS, err)

    def test_a_bit_outside_the_bitmap_is_a_compile_error(self):
        rc, err = _check("TFW_APP_CAP(31u)", "TFW_APP_OTA_NONE")
        self.assertNotEqual(rc, 0)
        self.assertIn(_LACKS, err)

    def test_more_slots_than_the_board_has_is_a_compile_error(self):
        for ota, *board in (("TFW_APP_OTA_AB", "atmega328p"),
                            ("TFW_APP_OTA_AB", "mps2-an505"),
                            ("3u", "atmega2560")):
            with self.subTest(ota=ota, board=board):
                rc, err = _check("TFW_APP_CAP(TFW_CAPBIT_GPIO)", ota, *_slot_flags(*board))
                self.assertNotEqual(rc, 0)
                self.assertIn(_SLOTS, err)
                self.assertNotIn(_LACKS, err)

    def test_slots_the_board_has_compile(self):
        # Fewer slots than the board has compile too, so the bound is <=.
        for ota, *board in (("TFW_APP_OTA_SINGLE", "atmega328p"),
                            ("TFW_APP_OTA_SINGLE", "atmega2560"),
                            ("TFW_APP_OTA_AB", "atmega2560"),
                            ("TFW_APP_OTA_AB", "mps2-an505", "BOOT_AB=1")):
            with self.subTest(ota=ota, board=board):
                rc, err = _check("TFW_APP_CAP(TFW_CAPBIT_GPIO)", ota, *_slot_flags(*board))
                self.assertEqual(rc, 0, err)


if __name__ == "__main__":
    unittest.main()
