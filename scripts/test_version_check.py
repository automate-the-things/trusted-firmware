# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The Makefile checks VERSION on every build (review #1645 round 3), not only
# under ALIAS_UCCS_V3=1: `make version` echoes it in a recipe and mk/boot.mk
# names a file with it, so text a shell or a C comment misreads is refused
# while make parses, before any recipe runs, and a make function in it never
# runs. Needs make only.

import os
import shutil
import subprocess
import tempfile
import unittest

_REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_MAKE = shutil.which("make")


def _env():
    env = dict(os.environ)
    for name in ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "VERSION", "ALIAS_UCCS_V3"):
        env.pop(name, None)
    return env


@unittest.skipUnless(_MAKE, "make is needed")
class VersionCheckTest(unittest.TestCase):
    def _make(self, *args):
        return subprocess.run(
            [_MAKE, "-s", "--no-print-directory", "-C", _REPO] + list(args),
            env=_env(), capture_output=True, text=True, timeout=120)

    def test_a_valid_version_prints(self):
        p = self._make("version", "ALIAS_UCCS_V3=0", "VERSION=0.5.1-rc.1+build_2")
        self.assertEqual(0, p.returncode, p.stderr)
        self.assertEqual("0.5.1-rc.1+build_2", p.stdout.strip())
        p = self._make("version")
        self.assertEqual(0, p.returncode, p.stderr)
        with open(os.path.join(_REPO, "VERSION"), encoding="utf-8") as f:
            self.assertEqual(f.read().strip(), p.stdout.strip())

    def test_text_a_shell_misreads_is_refused_on_the_default_build(self):
        for bad in ("1;x", '1"2', "1'2", "1`id`2", "1$(id)2", "1 2", "1\n2", "1*/2", ""):
            for v3 in ("ALIAS_UCCS_V3=0", "ALIAS_UCCS_V3=1"):
                with self.subTest(version=bad, v3=v3):
                    p = self._make("-n", "version", v3, "VERSION=" + bad)
                    self.assertNotEqual(0, p.returncode, p.stdout)
                    self.assertIn("VERSION ", p.stderr)
                    self.assertEqual("", p.stdout)

    def test_a_make_function_in_version_is_not_run(self):
        with tempfile.TemporaryDirectory() as tmp:
            ran = os.path.join(tmp, "ran")
            p = self._make("-n", "version", "VERSION=1$(shell touch " + ran + ")2")
            self.assertNotEqual(0, p.returncode)
            self.assertIn("VERSION may hold only", p.stderr)
            self.assertFalse(os.path.exists(ran), "VERSION's make function ran")


if __name__ == "__main__":
    unittest.main()
