"""Runs the code-review template's v5.12.13 to v5.13.0, v5.14.0, v5.14.1, v5.14.2, v5.14.3, v5.14.4, v5.14.5 and v5.14.7 suites (handbook testdata, verbatim) against .github/workflows/code-review.yml."""
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent


class CodeReviewWorkflowTests(unittest.TestCase):
    def run_suite(self, name):
        suite = ROOT / "scripts" / "testdata" / name
        r = subprocess.run([sys.executable, "-I", str(suite), str(ROOT / ".github" / "workflows" / "code-review.yml")],
                           capture_output=True, text=True, timeout=300)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("ALL PASS", r.stdout)

    def run_sibling_suite(self, name):
        """A suite that reads HERE.parent/code-review.yml, as in the handbook
        layout: run a copy beside a copy of the repository's workflow."""
        with tempfile.TemporaryDirectory() as d:
            tmp = pathlib.Path(d)
            (tmp / "testdata").mkdir()
            shutil.copyfile(ROOT / "scripts" / "testdata" / name, tmp / "testdata" / name)
            shutil.copyfile(ROOT / ".github" / "workflows" / "code-review.yml", tmp / "code-review.yml")
            r = subprocess.run([sys.executable, "-I", str(tmp / "testdata" / name)],
                               capture_output=True, text=True, timeout=300, cwd=d)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("ALL PASS", r.stdout)

    def test_drafts_are_not_reviewed(self):
        self.run_suite("code-review-v51213-tests.py")

    def test_only_code_on_a_row_pr_is_reviewed(self):
        self.run_suite("code-review-v51214-tests.py")

    def test_an_incomplete_review_is_not_a_finding(self):
        self.run_suite("code-review-v51215-tests.py")

    def test_the_fold_view_of_v5_13_0(self):
        self.run_suite("code-review-v5130-tests.py")

    def test_merge_queue_review_gate_of_v5_14_0(self):
        # #1348, Codex round 2 P1: the queue gate's own suite (approved head
        # passes; stale or dismissed approval, changes requested, hold and an
        # unreadable API fail closed).
        self.run_sibling_suite("code-review-v5140-tests.py")

    def test_rearm_enqueues_a_clean_pr_of_v5_14_1(self):
        self.run_suite("code-review-v5141-tests.py")

    def test_attempt_and_lineage_readers_of_v5_14_2(self):
        # Reads its v5.12.7 and v5.12.13 sibling suites from scripts/testdata.
        self.run_suite("code-review-v5142-tests.py")

    def test_v5_14_3(self):
        # handbook issue 172: code-review v5.14.3 suite, vendored from handbook main.
        self.run_suite("code-review-v5143-tests.py")

    def test_v5_14_4(self):
        # code-review v5.14.4 suite, vendored from handbook main: reviews are
        # never parked; needs-owner is the only hold.
        self.run_suite("code-review-v5144-tests.py")

    def test_v5_14_5(self):
        # code-review v5.14.5 suite, vendored from handbook main: five review
        # rounds, no needs-coordinator, the gate names the true cause.
        self.run_suite("code-review-v5145-tests.py")

    def test_v5_14_7(self):
        # code-review v5.14.7 suite, vendored from handbook main: the
        # config-only class, the needs-owner restart and REVIEWED_PATHS. It
        # loads the v5.13.0 and v5.12.10 suites from scripts/testdata.
        self.run_suite("code-review-v5147-tests.py")


if __name__ == "__main__":
    unittest.main()
