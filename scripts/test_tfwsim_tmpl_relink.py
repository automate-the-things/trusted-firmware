# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# That changing TFWSIM_ALIAS_TMPL relinks tfwsim-atecc608a (#1447): the
# binary's path is the same for both templates, so mk/host.mk makes it depend
# on a stamp holding the value. Builds in a temporary build directory, so it
# needs cc.

import hashlib
import os
import shutil
import subprocess
import tempfile
import unittest

_REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_MAKE = shutil.which("make")
_CC = shutil.which("cc") or shutil.which("gcc")


@unittest.skipIf(_MAKE is None or _CC is None, "no make or cc")
class TfwsimTmplRelinkTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.build = tmp.name
        self.binary = os.path.join(self.build, "host", "tfwsim-atecc608a")

    def _make(self, *args):
        env = dict(os.environ)
        for name in ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "APP_DIR",
                     "TFWSIM_ALIAS_TMPL"):
            env.pop(name, None)
        p = subprocess.run(
            [_MAKE, "-s", "--no-print-directory", "-C", _REPO,
             "tfwsim-atecc608a", "BUILD_DIR=" + self.build] + list(args),
            env=env, capture_output=True, text=True, timeout=600)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)

    def _digest(self):
        with open(self.binary, "rb") as f:
            return hashlib.sha256(f.read()).hexdigest()

    def test_template_change_relinks_and_same_value_does_not(self):
        self._make("TFWSIM_ALIAS_TMPL=v2")
        v2 = self._digest()

        self._make()
        self.assertNotEqual(self._digest(), v2,
                            "a default build after a v2 build kept the v2 binary")
        mtime = os.stat(self.binary).st_mtime_ns

        self._make()
        self.assertEqual(os.stat(self.binary).st_mtime_ns, mtime,
                         "a second default build relinked")


if __name__ == "__main__":
    unittest.main()
