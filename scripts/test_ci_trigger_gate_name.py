"""Runs the ci-template v1.81.1 suite (handbook testdata, verbatim) against .github/workflows/ci.yml: no labeled or unlabeled pull_request trigger, and the gate job is named CI Gate."""
import pathlib
import subprocess
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent


class CITriggerGateNameTests(unittest.TestCase):
    def test_trigger_list_and_gate_name(self):
        suite = ROOT / "scripts" / "testdata" / "ci-trigger-gate-name-tests.py"
        r = subprocess.run([sys.executable, "-I", str(suite), str(ROOT / ".github" / "workflows" / "ci.yml")],
                           capture_output=True, text=True, timeout=300)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("ALL PASS", r.stdout)


if __name__ == "__main__":
    unittest.main()
