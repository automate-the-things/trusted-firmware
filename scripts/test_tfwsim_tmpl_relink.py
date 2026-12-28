# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# That changing TFWSIM_ALIAS_TMPL relinks tfwsim-atecc608a and tfwsim-manifest
# (#1447): each binary's path is the same for both templates, so mk/host.mk
# makes them depend on a stamp holding the value. Builds in a temporary build
# directory, so it needs make and cc, and fails without them.

import hashlib
import os
import shutil
import subprocess
import tempfile
import unittest

_REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_MAKE = shutil.which("make")
_CC = shutil.which("cc") or shutil.which("gcc")


_TARGETS = ("tfwsim-atecc608a", "tfwsim-manifest")


class TfwsimTmplRelinkTest(unittest.TestCase):
    def setUp(self):
        self.assertIsNotNone(_MAKE, "make not found")
        self.assertIsNotNone(_CC, "cc not found")
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.build = tmp.name
        self.binaries = {t: os.path.join(self.build, "host", t)
                         for t in _TARGETS}

    def _make(self, *args):
        env = dict(os.environ)
        for name in ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "APP_DIR",
                     "TFWSIM_ALIAS_TMPL"):
            env.pop(name, None)
        p = subprocess.run(
            [_MAKE, "-s", "--no-print-directory", "-C", _REPO]
            + list(_TARGETS) + ["BUILD_DIR=" + self.build] + list(args),
            env=env, capture_output=True, text=True, timeout=900)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)

    def _digests(self):
        out = {}
        for t, path in self.binaries.items():
            with open(path, "rb") as f:
                out[t] = hashlib.sha256(f.read()).hexdigest()
        return out

    def _mtimes(self):
        return {t: os.stat(path).st_mtime_ns
                for t, path in self.binaries.items()}

    def test_template_change_relinks_and_same_value_does_not(self):
        # The default is v2 (mk/host.mk): a v1 build, then a default one.
        self._make("TFWSIM_ALIAS_TMPL=v1")
        v1 = self._digests()

        self._make()
        now = self._digests()
        for t in _TARGETS:
            with self.subTest(target=t):
                self.assertNotEqual(
                    now[t], v1[t],
                    "a default build after a v1 build kept the v1 " + t)
        mtimes = self._mtimes()

        self._make()
        again = self._mtimes()
        for t in _TARGETS:
            with self.subTest(target=t):
                self.assertEqual(again[t], mtimes[t],
                                 "a second default build relinked " + t)

if __name__ == "__main__":
    unittest.main()
