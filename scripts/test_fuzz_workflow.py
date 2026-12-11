#!/usr/bin/env python3
"""fuzz.yml, the handbook's nightly Go fuzz workflow (v3), read as text (#1045).

The repository has no root go.mod: the fuzz targets live in the sdk/go and
xkms modules, so the workflow lists and runs them per module. These tests
pin that, the hosted runner (owner ruling 999), the failure-issue job of v3
and the triggers (schedule and dispatch only, never a push or a PR).

Run: python3 scripts/test_fuzz_workflow.py
"""

import os
import re
import unittest

from test_ci_workflow_text import load

HERE = os.path.dirname(os.path.abspath(__file__))
PATH = os.path.join(HERE, "..", ".github", "workflows", "fuzz.yml")
MODULES = ("sdk/go", "xkms")


class FuzzWorkflow(unittest.TestCase):
    maxDiff = 400

    @classmethod
    def setUpClass(cls):
        cls.wf = load(PATH)
        with open(PATH, encoding="utf-8") as f:
            cls.text = f.read()
        cls.fuzz = cls.wf["jobs"]["fuzz"]
        cls.steps = {s.get("name", s.get("uses", "")): s for s in cls.fuzz["steps"]}

    def run_text(self, prefix):
        names = [n for n in self.steps if n.startswith(prefix)]
        self.assertEqual(len(names), 1, prefix)
        return self.steps[names[0]]["run"]

    def test_both_modules_listed(self):
        self.assertEqual(self.wf["env"]["FUZZ_MODULES"].split(), list(MODULES))
        for m in MODULES:
            self.assertTrue(os.path.isfile(os.path.join(HERE, "..", m, "go.mod")), m)
        self.assertFalse(os.path.isfile(os.path.join(HERE, "..", "go.mod")))

    def test_targets_listed_and_run_in_their_module(self):
        listing = self.run_text("List the fuzz targets")
        self.assertIn("for mod in $FUZZ_MODULES; do", listing)
        self.assertIn('(cd "$mod" && go test -tags="$FUZZ_TAGS" -run=\'^$\' -list=\'^Fuzz\' $FUZZ_PKGS)', listing)
        self.assertIn("print m, $2, t[i]", listing)
        fuzzing = self.run_text("Fuzz tonight's targets")
        self.assertIn("while read -r mod pkg target; do", fuzzing)
        self.assertIn('(cd "$mod" && go test -tags="$FUZZ_TAGS" -run=\'^$\' -fuzz=', fuzzing)
        cover = self.run_text("Coverage of the fuzzed packages")
        self.assertIn("while read -r mod pkg; do", cover)
        self.assertIn('(cd "$mod" && go test', cover)

    def test_tags_and_go_version_as_the_makefile_and_nightly(self):
        self.assertEqual(self.wf["env"]["FUZZ_TAGS"].split(), ["tfwsim", "codec_json"])
        self.assertEqual(self.wf["env"]["FUZZ_ROW_ISSUE"], "")
        nightly = load(os.path.join(HERE, "..", ".github", "workflows", "nightly.yml"))
        self.assertEqual(self.wf["env"]["GO_VERSION"], nightly["env"]["GO_VERSION"])
        setup = [s for s in self.fuzz["steps"] if s.get("uses", "").startswith("actions/setup-go@")]
        self.assertEqual(len(setup), 1)
        self.assertEqual(setup[0]["with"]["go-version"], "${{ env.GO_VERSION }}")
        self.assertNotIn("go-version-file", setup[0]["with"])
        self.assertEqual(setup[0]["with"]["cache-dependency-path"].split(), ["sdk/go/go.sum", "xkms/go.sum"])

    def test_hosted_runner_on_github(self):
        self.assertEqual(self.fuzz["runs-on"],
                         "${{ github.server_url == 'https://github.com' && 'ubuntu-latest' || 'batch' }}")
        for name, job in self.wf["jobs"].items():
            self.assertFalse("self-hosted" in job.get("runs-on", ""), name)

    def test_failure_issue_job(self):
        job = self.wf["jobs"]["failure-issue"]
        self.assertEqual(job["uses"], "./.github/workflows/failure-issue.yml")
        self.assertEqual(job["needs"], "[fuzz]")
        cond = job["if"]
        self.assertTrue(cond.startswith("${{ always() && "), cond)
        self.assertIn("github.server_url == 'https://github.com'", cond)
        self.assertIn("github.ref == 'refs/heads/main'", cond)
        self.assertIn("(github.event_name == 'schedule' || github.event_name == 'workflow_dispatch')", cond)
        self.assertEqual(job["with"]["needs"], "${{ toJSON(needs) }}")

    def test_schedule_and_dispatch_only(self):
        self.assertEqual(sorted(self.wf["on"]), ["schedule", "workflow_dispatch"])
        self.assertNotRegex(self.text, r"(?m)^\s*(pull_request\w*|push)\s*:")

    def test_cron_minute_used_by_no_other_workflow(self):
        cron = self.wf["on"]["schedule"][0]["cron"]
        minute = cron.split()[0]
        wfdir = os.path.dirname(PATH)
        for name in sorted(os.listdir(wfdir)):
            if name == "fuzz.yml" or not name.endswith((".yml", ".yaml")):
                continue
            with open(os.path.join(wfdir, name), encoding="utf-8") as f:
                for other in re.findall(r"cron:\s*'([^']*)'", f.read()):
                    with self.subTest(workflow=name, cron=other):
                        self.assertNotEqual(other.split()[0], minute)

    def test_every_change_from_the_template_is_noted(self):
        # The template's CUSTOMIZE markers are all replaced by `# customized:` notes.
        self.assertNotIn("# CUSTOMIZE\n", self.text)
        self.assertNotRegex(self.text, r"(?m)^\s+\S.*# CUSTOMIZE")
        self.assertIn("# customized:", self.text)


if __name__ == "__main__":
    unittest.main()
