# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Runs the CI template's image-once suite (handbook
testdata/ci-image-once-tests.py, in scripts/testdata/ with the paths and the
counts read through ci_data.py; this repository's values are in
.github/ci-template-data.json) against scripts/ci-image-once.sh,
scripts/ci-image-cache.sh, scripts/reap-stale-ci-stacks.sh and the workflows:
a host builds an image once per run, each run uses a tag of its own, and
every build in ci.yml, nightly.yml and scans.yml goes through the helper.

Stdlib only; `make scripts-test` discovers it.
"""
import pathlib
import subprocess
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent


class CiImageOnceTests(unittest.TestCase):
    def test_an_image_is_built_once_per_run_and_host_under_the_runs_own_tag(self):
        suite = ROOT / "scripts" / "testdata" / "ci-image-once-tests.py"
        r = subprocess.run([sys.executable, "-I", str(suite)], capture_output=True, text=True, timeout=600, cwd=ROOT)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("ok: ci-image-once.sh O1 to O21", r.stdout)


if __name__ == "__main__":
    unittest.main()
