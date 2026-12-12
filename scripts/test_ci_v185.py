# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Runs the CI template's v1.85 suite (handbook testdata/ci-v185-tests.py,
copied unchanged to scripts/testdata/ci-v185-tests.py; this repository's
values are in .github/ci-template-data.json, read by ci_data.py) against
.github/workflows/ci.yml, scripts/ci-image-cache.sh and
scripts/in-toolchain-image.sh: every image is built at most once per run, the
hosted Go cache is saved on main only, and the cache trust classes hold.

Stdlib only; `make scripts-test` discovers it.
"""
import pathlib
import subprocess
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent


class CiV185Tests(unittest.TestCase):
    def test_image_built_once_hosted_go_cache_trust_classes(self):
        suite = ROOT / "scripts" / "testdata" / "ci-v185-tests.py"
        r = subprocess.run([sys.executable, "-I", str(suite)], capture_output=True, text=True, timeout=600, cwd=ROOT)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("ci-v185-tests: 0 failure(s)", r.stdout)


if __name__ == "__main__":
    unittest.main()
