# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Runs scripts/testdata/spec-roadmap-check-tests.py, the cases of the
SPEC/ROADMAP agreement check (scripts/spec-roadmap-check.py), so a checker
that always prints PASS fails `make scripts-test` (#1601).

Stdlib only; `make scripts-test` discovers it.
"""
import pathlib
import subprocess
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent


class SpecRoadmapCheckTests(unittest.TestCase):
    def test_spec_roadmap_check_cases(self):
        suite = ROOT / "scripts" / "testdata" / "spec-roadmap-check-tests.py"
        r = subprocess.run([sys.executable, "-I", str(suite)], capture_output=True, text=True, timeout=600, cwd=ROOT)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("ALL PASS", r.stdout)


if __name__ == "__main__":
    unittest.main()
