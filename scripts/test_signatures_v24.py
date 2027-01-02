# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Runs the signatures template's suite (handbook
testdata/signatures-v24-tests.py, in scripts/testdata/ with its path read
through ci_data.py) against .github/workflows/signatures.yml: an edit of a
pull request's title or body cancels no run, a new base or a new commit
replaces the run before it, and the required check is never skipped.

Stdlib only; `make scripts-test` discovers it.
"""
import pathlib
import subprocess
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent


class SignaturesV24Tests(unittest.TestCase):
    def test_a_title_edit_cancels_no_run(self):
        suite = ROOT / "scripts" / "testdata" / "signatures-v24-tests.py"
        r = subprocess.run([sys.executable, "-I", str(suite)], capture_output=True, text=True, timeout=120, cwd=ROOT)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == "__main__":
    unittest.main()
