# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for mk/arch/cortex-m-targets.mk's tz-size-check (make scripts-test).

Each run makes the target for mps2-an505 with stubs first on PATH: a compiler
that only creates its outputs, and an nm that prints <image>.nm from the
test's directory, or fails where that file is absent. No Cortex-M toolchain.
"""

import os
import subprocess
import tempfile
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

GCC_STUB = """#!/usr/bin/env bash
while [ $# -gt 0 ]; do
    case $1 in
    -o) : > "${2:?}"; shift;;
    -Wl,--out-implib=*) : > "${1#*=}";;
    esac
    shift
done
"""

NM_STUB = """#!/usr/bin/env bash
exec cat "$STUB_DIR/$(basename "$1" .elf).nm"
"""

SECURE = {
    "__tz_code_used": 0x800, "__tz_code_size": 0x10000,
    "__tz_nsc_used": 0x20, "__tz_nsc_size": 0x1000,
    "__tz_ram_used": 0x400, "__tz_ram_size": 0x8000,
}
NONSECURE = {k: v for k, v in SECURE.items() if "_nsc_" not in k}


class TestTzSizeCheck(unittest.TestCase):
    def check(self, secure, nonsecure):
        """Makes tz-size-check on the two images' symbols; None: nm fails."""
        with tempfile.TemporaryDirectory() as tmp:
            for name, text in (("gcc", GCC_STUB), ("nm", NM_STUB)):
                path = os.path.join(tmp, "arm-none-eabi-" + name)
                with open(path, "w") as f:
                    f.write(text)
                os.chmod(path, 0o755)
            for img, syms in (("tz_s", secure), ("tz_ns", nonsecure)):
                if syms is None:
                    continue
                with open(os.path.join(tmp, img + ".nm"), "w") as f:
                    f.writelines(f"{v:08x} A {k}\n" for k, v in syms.items())
            env = {k: v for k, v in os.environ.items()
                   if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL")}
            env.update(PATH=tmp + os.pathsep + env["PATH"], STUB_DIR=tmp)
            return subprocess.run(
                ["make", "--no-print-directory", "-C", REPO, "tz-size-check",
                 "BOARD=mps2-an505", "TZ=1", f"TZ_DIR={tmp}/out"],
                env=env, capture_output=True, text=True, timeout=60)

    def assertRefused(self, got, message):
        self.assertNotEqual(got.returncode, 0, got.stdout + got.stderr)
        self.assertIn(message, got.stdout)

    def test_images_inside_their_regions_pass(self):
        got = self.check(SECURE, NONSECURE)
        self.assertEqual(got.returncode, 0, got.stdout + got.stderr)

    def test_an_nm_that_fails_is_refused(self):
        for img, args in (("tz_s", (None, NONSECURE)), ("tz_ns", (SECURE, None))):
            with self.subTest(img=img):
                got = self.check(*args)
                self.assertRefused(
                    got, f"cannot measure {img}: arm-none-eabi-nm failed")

    def test_each_missing_symbol_is_refused(self):
        for img, syms in (("tz_s", SECURE), ("tz_ns", NONSECURE)):
            for name in syms:
                with self.subTest(img=img, name=name):
                    rest = {k: v for k, v in syms.items() if k != name}
                    got = self.check(*((rest, NONSECURE) if img == "tz_s"
                                       else (SECURE, rest)))
                    self.assertRefused(
                        got, f"cannot measure {img}: a __tz_ symbol is missing")

    def test_each_value_past_its_region_is_refused(self):
        for img, syms in (("tz_s", SECURE), ("tz_ns", NONSECURE)):
            for name in (n for n in syms if n.endswith("_used")):
                with self.subTest(img=img, name=name):
                    over = dict(syms)
                    over[name] = syms[name.replace("_used", "_size")] + 1
                    got = self.check(*((over, NONSECURE) if img == "tz_s"
                                       else (SECURE, over)))
                    self.assertRefused(
                        got, f"TZ BUDGET EXCEEDED for mps2-an505 {img}")


if __name__ == "__main__":
    unittest.main()
