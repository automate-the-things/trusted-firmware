#!/usr/bin/env python3
"""Checks on the runner-label policy and the nightly misconfiguration scans
(#613, Codex round 3).

1. The `Runner labels (ruling 633)` step keeps an unknown left operand of
   `||`: GitHub returns the left operand when it is truthy, so
   `vars.CI_RUNNER || 'ubuntu-latest'` may select any runner. Such a runs-on
   is not a standard hosted image (c), and with a waiver it is still checked
   as a possible `release` job.
2. In nightly.yml, both misconfiguration-scan steps after the Trivy
   vulnerability gate carry a status function (`!cancelled()`), so a failed
   gate does not skip them, and each checks its scanner prerequisite.
3. ci-template v1.49 (ruling 1051, handbook #83): ci.yml's preflight job
   alone may read vars.CI_PREFLIGHT_RUNS_ON. Its runs-on is checked unset,
   where exactly [self-hosted, linux, x64, bigdisk] passes too, and set to
   the fallback `"ubuntu-latest"`, where it must give a standard image; the
   schedule guard's AGENT_TOKEN is passed off github.com only.
4. ci-template v1.50 and v1.51, code-review-template v5.12.8 (DS-9792): a
   short queued list is a lower bound for the overflow, every runs-on is
   also read under pull_request_target, and code-review.yml's new-head
   cancel step cancels only older runs on another head.
5. ci-template v1.52, code-review-template v5.12.10 (DS-9857, DS-9862, DS-9887): a
   fork's pull request, under pull_request as under pull_request_target,
   never reaches a self-hosted runner, so preflight's runs-on names the
   fork clause before the variable.
6. ci-template v1.53 (ruling 1087): on main the concurrency group is
   `main-{event}`, without the commit sha, so a newer main run cancels the
   older one.
7. ci-template v1.54 (ruling 1137; DS-10280 / ruling 1149: v1.54 ported):
   preflight's `Balanced runner pool (ruling 1137)` step sends a run hosted
   with a ::warning on a failed call (a reply that is not 200, more than 1000
   entries), and a fork's head to the hosted default with a ::notice.
   ci-template v1.59: a listing short of its total_count is a lower bound,
   counted and still chosen from, with a ::notice (C8, C9, C12, C13).
8. Codex round 1 P1 on #1042: the balancing decision is run against a fake
   API with run and job lists per URL. v1.85.2 (ruling 1914): hosted first,
   so the run goes hosted while H < HS; the Dells are full when S1 >= C1,
   when S2 plus this run's RUN_D bigdisk-docker jobs passes C2, or when a
   self-hosted job of this repository is queued; one
   full pool sends the run to the other, both full take the shorter queue
   and equal queues go self-hosted; uncounted jobs stay uncounted; a fork's head
   stays hosted where self-hosted would win, and so does an event the
   self-hosted runners refuse (anything but a push to main and a pull
   request). Both self-hosted label lists
   are asserted exactly, and each test also asserts the self-hosted side
   of its boundary.
9. code-review-template v5.12.11 (ruling 1079): code-review.yml is the
   handbook template byte for byte; the header names v5.12.11.
10. #653 Codex round 2: a runs-on is read under every event the release
   guard knows (workflow_run, merge_group, release, create, issue_comment,
   repository_dispatch), so a format()-built `release`, an unwaived
   `self-hosted` or a `codex` label gated on github.event_name cannot pass.
11. #653 Codex round 3: a runs-on that computes a value (format, join, toJSON,
   fromJSON of a literal) is refused unless waived, and a waived one is
   checked as a release job.
12. ci-template v1.54 and code-review-template v5.12.12 (DS-10252):
   code-review.yml's scope job may take exactly the bigdisk pool literal,
   fromJSON of ["self-hosted","linux","x64","bigdisk"], for a same-repository
   head only.

Run: python3 scripts/test_ci_runner_expr.py
"""

import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unittest

from test_ci_workflow_text import load

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
CI = os.path.join(REPO, ".github", "workflows", "ci.yml")
NIGHTLY = os.path.join(REPO, ".github", "workflows", "nightly.yml")
# ci-template v1.80: the Trivy jobs live in scans.yml, which nightly.yml calls.
SCANS = os.path.join(REPO, ".github", "workflows", "scans.yml")
OPEN = "$" "{{"


def policy_script():
    found = [s for job in load(CI)["jobs"].values() for s in job.get("steps", [])
             if s.get("name") == "Runner labels (ruling 633)"]
    if len(found) != 1:
        raise AssertionError("ci.yml has %d runner-label steps" % len(found))
    lines = found[0]["run"].splitlines()
    start = lines.index("python3 -I - <<'PY'")
    return "\n".join(lines[start + 1:lines.index("PY", start)]) + "\n"


def run_policy(workflow, name="x.yml"):
    """Run the runner-label step on a repository holding only this workflow."""
    with tempfile.TemporaryDirectory() as d:
        wf = os.path.join(d, ".github", "workflows")
        os.makedirs(wf)
        with open(os.path.join(wf, name), "w", encoding="utf-8") as f:
            f.write(workflow)
        return subprocess.run(["python3", "-I", "-"], input=policy_script(), cwd=d,
                              capture_output=True, text=True, timeout=60)


def job(runs_on, cond=None, name="j"):
    text = "on:\n  push:\n  pull_request:\njobs:\n  %s:\n    runs-on: %s\n" % (name, runs_on)
    if cond:
        text += "    if: %s\n" % cond
    return text + "    steps:\n      - run: true\n"


class RunnerExpression(unittest.TestCase):
    def test_variable_fallback_is_not_hosted(self):
        r = run_policy(job(OPEN + " vars.CI_RUNNER || 'ubuntu-latest' }}"))
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("(c)", r.stdout)

    def test_parenthesised_fallback_is_not_hosted(self):
        r = run_policy(job(OPEN + " (vars.CI_RUNNER) || ('ubuntu-latest') }}"))
        self.assertNotEqual(r.returncode, 0, r.stdout)

    def test_waived_variable_fallback_is_checked_as_release(self):
        ro = OPEN + " vars.CI_RUNNER || 'ubuntu-latest' }}   # self-hosted: hardware: bench"
        r = run_policy(job(ro))
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("release", r.stdout)
        r = run_policy(job(ro, OPEN + " github.event_name == 'pull_request' }}"))
        self.assertNotEqual(r.returncode, 0, r.stdout)

    def test_waived_variable_fallback_passes_when_restricted(self):
        ro = OPEN + " vars.CI_RUNNER || 'ubuntu-latest' }}   # self-hosted: hardware: bench"
        cond = "github.event_name == 'push' && github.ref == 'refs/heads/main'"
        r = run_policy(job(ro, cond))
        self.assertEqual(r.returncode, 0, r.stdout)

    def test_waived_evaluated_release_is_checked_as_release(self):
        # #613 round 4: format() evaluates to `release` though its text names none.
        ro = OPEN + " format('{0}{1}', 're', 'lease') }}   # self-hosted: hardware: bench"
        r = run_policy(job(ro))
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("names `release`", r.stdout)
        r = run_policy(job(ro, OPEN + " github.event_name == 'pull_request' }}"))
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("(a)", r.stdout)

    def test_waived_evaluated_release_passes_when_restricted(self):
        ro = OPEN + " format('{0}{1}', 're', 'lease') }}   # self-hosted: hardware: bench"
        cond = "github.event_name == 'push' && github.ref == 'refs/heads/main'"
        r = run_policy(job(ro, cond))
        self.assertEqual(r.returncode, 0, r.stdout)

    def test_computed_ref_comparison_is_not_hosted(self):
        # #653 Codex round 3: no literal names develop or release, so the
        # sampled refs never select the computed value.
        r = run_policy(job(OPEN + " github.ref_name == format('{0}{1}', 'de', 'velop')"
                                  " && format('{0}{1}', 're', 'lease') || 'ubuntu-latest' }}"))
        with self.subTest(runs_on="release"):
            self.assertNotEqual(r.returncode, 0, r.stdout)
        r = run_policy(job(OPEN + " github.ref_name == format('{0}{1}', 'de', 'velop')"
                                  " && 'self-hosted' || 'ubuntu-latest' }}"))
        with self.subTest(runs_on="self-hosted"):
            self.assertNotEqual(r.returncode, 0, r.stdout)
            self.assertIn("(c)", r.stdout)

    def test_waived_computed_ref_is_checked_as_release(self):
        ro = (OPEN + " github.ref_name == format('{0}{1}', 'de', 'velop')"
              " && format('{0}{1}', 're', 'lease') || 'ubuntu-latest' }}   # self-hosted: hardware: bench")
        r = run_policy(job(ro))
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("names `release`", r.stdout)
        cond = "github.event_name == 'push' && github.ref == 'refs/heads/main'"
        r = run_policy(job(ro, cond))
        self.assertEqual(r.returncode, 0, r.stdout)

    def test_known_operands_still_pass(self):
        for ro in ("ubuntu-latest",
                   OPEN + " github.server_url == 'https://github.com' && 'ubuntu-latest' || 'bigdisk' }}"):
            with self.subTest(runs_on=ro):
                r = run_policy(job(ro))
                self.assertEqual(r.returncode, 0, r.stdout)

    def test_repository_passes(self):
        r = subprocess.run(["python3", "-I", "-"], input=policy_script(), cwd=REPO,
                           capture_output=True, text=True, timeout=120)
        self.assertEqual(r.returncode, 0, r.stdout)

    # v1.54 (DS-10252): code-review.yml v5.12.12's scope job takes the bigdisk
    # pool literal for a same-repository head only.
    POOL = "fromJSON('[\"self-hosted\",\"linux\",\"x64\",\"bigdisk\"]')"
    SAME_REPO = "github.event.pull_request.head.repo.full_name == github.repository"

    def test_guarded_pool_literal_passes_in_code_review(self):
        ro = (OPEN + " github.server_url == 'https://github.com' && (%s && %s || 'ubuntu-latest') || 'bigdisk' }}"
              % (self.SAME_REPO, self.POOL))
        r = run_policy(job(ro), name="code-review.yml")
        self.assertEqual(r.returncode, 0, r.stdout)

    def test_unguarded_pool_literal_is_refused(self):
        ro = OPEN + " github.server_url == 'https://github.com' && (%s || 'ubuntu-latest') || 'bigdisk' }}" % self.POOL
        r = run_policy(job(ro), name="code-review.yml")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("(c)", r.stdout)

    def test_guarded_pool_literal_is_refused_outside_code_review(self):
        ro = (OPEN + " github.server_url == 'https://github.com' && (%s && %s || 'ubuntu-latest') || 'bigdisk' }}"
              % (self.SAME_REPO, self.POOL))
        r = run_policy(job(ro), name="ci.yml")
        self.assertNotEqual(r.returncode, 0, r.stdout)

    def test_other_literal_is_still_computed(self):
        pool = self.POOL.replace("bigdisk", "bigdisk-docker")
        ro = (OPEN + " github.server_url == 'https://github.com' && (%s && %s || 'ubuntu-latest') || 'bigdisk' }}"
              % (self.SAME_REPO, pool))
        r = run_policy(job(ro), name="code-review.yml")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("format/join/toJSON/fromJSON", r.stdout)


RELEASE_RO = "[self-hosted, release]   # self-hosted: hardware: bench"


class ReleaseGuardBranches(unittest.TestCase):
    """#613 round 5: a release job's `if` is tried under every branch (and, on
    workflow_dispatch, every tag) it names, and under one it does not name."""

    def test_branches_outside_ctx_are_rejected(self):
        for cond in ("github.event_name == 'push' && github.ref == 'refs/heads/develop'",
                     "github.event_name == 'push' && github.ref_name == 'develop'",
                     "github.event_name == 'push' && github.event.ref == 'refs/heads/develop'",
                     "github.event_name == 'push' && github.ref == 'refs/heads/Develop'",
                     "github.event_name == 'push' && github.ref == 'refs/heads/release/1.x'",
                     "github.event_name == 'push' && github.ref_name == 'release/1.x'",
                     "github.event_name == 'push' && startsWith(github.ref, 'refs/heads/rel')",
                     "github.event_name == 'push' && startsWith(github.ref_name, 'rel')",
                     "github.event_name == 'push' && contains(github.ref, 'dev')",
                     "github.event_name == 'push' && endsWith(github.ref_name, '1.x')",
                     "github.event_name == 'push' && contains(github.ref_name, 'a') && contains(github.ref_name, 'b')",
                     "github.event_name == 'push' && github.ref == format('refs/heads/{0}', 'develop')",
                     "github.event_name == 'push' && contains(fromJSON('[\"refs/heads/main\",\"refs/heads/develop\"]'), github.ref)",
                     "github.event_name == 'push' && github.ref_name == 1",
                     "github.event_name == 'push' && github.ref > 'refs/heads/m'",
                     "(github.ref == 'refs/heads/main' || github.ref == 'refs/heads/develop') && github.event_name == 'push'",
                     "github.event_name == 'push' && github.ref != 'refs/heads/feature' && github.ref != 'refs/heads/main'",
                     "github.event_name == 'workflow_dispatch' && github.ref == 'refs/heads/develop'",
                     "github.event_name == 'workflow_dispatch' && github.ref_name == 'develop'",
                     "github.event_name == 'workflow_dispatch' && github.ref == 'refs/tags/v2.0.0'"):
            with self.subTest(cond=cond):
                r = run_policy(job(RELEASE_RO, cond))
                self.assertNotEqual(r.returncode, 0, r.stdout)
                self.assertIn("(b) names `release`", r.stdout)

    def test_main_tags_and_dispatch_on_main_pass(self):
        for cond in ("github.event_name == 'push' && github.ref == 'refs/heads/main'",
                     "github.event_name == 'push' && github.ref_name == 'main' && github.ref_type == 'branch'",
                     "github.event_name == 'push' && startsWith(github.ref, 'refs/tags/')",
                     "github.event_name == 'push' && (github.ref == 'refs/heads/main' || startsWith(github.ref, 'refs/tags/v'))",
                     "github.event_name == 'push' && github.ref == 'refs/heads/main' && github.ref != 'refs/heads/develop'",
                     "github.event_name == 'workflow_dispatch' && github.ref == 'refs/heads/main'",
                     "(github.event_name == 'push' || github.event_name == 'workflow_dispatch') && github.ref == 'refs/heads/main'"):
            with self.subTest(cond=cond):
                r = run_policy(job(RELEASE_RO, cond))
                self.assertEqual(r.returncode, 0, r.stdout)

    def test_waived_runs_on_is_tried_on_the_branches_it_names(self):
        # #613 round 6 sweep: a waived runs-on is evaluated on every branch or
        # tag it names, not only on main and one fresh branch.
        for test in ("github.ref == 'refs/heads/develop'", "github.ref_name == 'develop'",
                     "startsWith(github.ref, 'refs/heads/rel')", "github.ref == 'refs/tags/v1'"):
            with self.subTest(test=test):
                ro = OPEN + f" {test} && format('{{0}}{{1}}', 're', 'lease') || 'ubuntu-latest' }}}}   # self-hosted: hardware: bench"
                r = run_policy(job(ro))
                self.assertNotEqual(r.returncode, 0, r.stdout)
                self.assertIn("release", r.stdout)

    def test_review_label_is_tried_on_the_branches_it_names(self):
        ro = OPEN + " github.ref_name == 'develop' && format('{0}{1}', 'co', 'dex') || 'ubuntu-latest' }}"
        r = run_policy(job(ro))
        self.assertNotEqual(r.returncode, 0, r.stdout)

    def test_runs_on_is_tried_on_every_guarded_event(self):
        # #653 Codex round 2: a runs-on gated on an event the release guard
        # knows is read under that event, not only under the hosted ones.
        for ev in ("workflow_run", "merge_group", "release", "create",
                   "issue_comment", "repository_dispatch"):
            with self.subTest(event=ev):
                head = "on:\n  %s:\n" % ev
                ro = OPEN + f" github.event_name == '{ev}' && format('{{0}}{{1}}', 're', 'lease') || 'ubuntu-latest' }}}}   # self-hosted: hardware: bench"
                r = run_policy(job(ro).replace("on:\n  push:\n  pull_request:\n", head))
                self.assertNotEqual(r.returncode, 0, r.stdout)
                self.assertIn("release", r.stdout)
                ro = OPEN + f" github.event_name == '{ev}' && 'self-hosted' || 'ubuntu-latest' }}}}"
                r = run_policy(job(ro).replace("on:\n  push:\n  pull_request:\n", head))
                self.assertNotEqual(r.returncode, 0, r.stdout)
                # Under release the event name itself names `release`: (b) first.
                self.assertIn("(b) names `release`" if ev == "release" else "(c)", r.stdout)
                ro = OPEN + f" github.event_name == '{ev}' && format('{{0}}{{1}}', 'co', 'dex') || 'ubuntu-latest' }}}}"
                r = run_policy(job(ro).replace("on:\n  push:\n  pull_request:\n", head))
                self.assertNotEqual(r.returncode, 0, r.stdout)


# v1.63: a push to main takes the main-only runner when both main labels are set.
PRE_RO = (OPEN + " github.server_url == 'https://github.com' && github.event_name == 'push'"
          " && github.ref == 'refs/heads/main' && vars.CI_MAIN_RUNNER_LABEL && vars.CI_MAIN_RUNNER_LABEL_DOCKER"
          " && fromJSON(format('[\"self-hosted\",\"linux\",\"x64\",\"{0}\"]', vars.CI_MAIN_RUNNER_LABEL)) ||"
          " github.server_url == 'https://github.com' && ((github.event_name == 'push' && github.ref == 'refs/heads/main')"
          " || (github.event_name == 'pull_request' && github.event.pull_request.head.repo.full_name == github.repository))"
          " && fromJSON(vars.CI_PREFLIGHT_RUNS_ON"
          " || '[\"self-hosted\",\"linux\",\"x64\",\"bigdisk\"]') || 'ubuntu-latest' }}")
# v1.51's runs-on: no fork clause, so a fork's pull request took the Dells.
PRE_RO_V151 = (OPEN + " github.server_url == 'https://github.com' && fromJSON(vars.CI_PREFLIGHT_RUNS_ON"
               " || '[\"self-hosted\",\"linux\",\"x64\",\"bigdisk\"]') || 'ubuntu-latest' }}")


class PreflightRunsOn(unittest.TestCase):
    """The template's testdata/runner-labels-tests.py part F, mirrored."""

    def test_preflight_bigdisk_or_fallback_passes(self):
        r = run_policy(job(PRE_RO, name="preflight"), "ci.yml")
        self.assertEqual(r.returncode, 0, r.stdout)

    def test_v1_51_preflight_fails_for_a_fork(self):
        # v1.52: without the fork clause a fork's head under pull_request
        # reaches the bigdisk pool, and the check names it.
        r = run_policy(job(PRE_RO_V151, name="preflight"), "ci.yml")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("pull_request: a fork never reaches a self-hosted runner", r.stdout)

    def test_other_job_reading_the_variable_reads_an_unknown(self):
        r = run_policy(job(PRE_RO, name="lint"), "ci.yml")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("(c)", r.stdout)

    def test_preflight_outside_ci_yml_reads_an_unknown(self):
        r = run_policy(job(PRE_RO, name="preflight"), "other.yml")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("(c)", r.stdout)

    def test_unset_must_be_exactly_bigdisk(self):
        ro = PRE_RO.replace('"bigdisk"', '"bigdisk-docker"')
        r = run_policy(job(ro, name="preflight"), "ci.yml")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("CI_PREFLIGHT_RUNS_ON unset", r.stdout)

    def test_set_must_give_a_standard_image(self):
        ro = (OPEN + " fromJSON(vars.CI_PREFLIGHT_RUNS_ON && '\"bigdisk\"'"
              " || '[\"self-hosted\",\"linux\",\"x64\",\"bigdisk\"]') }}")
        r = run_policy(job(ro, name="preflight"), "ci.yml")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn('CI_PREFLIGHT_RUNS_ON set to "ubuntu-latest"', r.stdout)

    def test_preflight_takes_the_dells_only_where_their_hook_runs_a_job(self):
        # With the variable unset: a push to main and a same-repository pull
        # request reach bigdisk; a schedule, a dispatch or another branch is hosted.
        ns = {}
        exec(policy_script().split("\nfiles = sorted(", 1)[0], ns)
        ro = PRE_RO
        dells = ["self-hosted", "linux", "x64", "bigdisk"]
        for event, ref, head, want in (("push", "refs/heads/main", "", dells),
                                       ("pull_request", "refs/pull/1/merge", "o/r", dells),
                                       ("schedule", "refs/heads/main", "", ["ubuntu-latest"]),
                                       ("workflow_dispatch", "refs/heads/main", "", ["ubuntu-latest"]),
                                       ("push", "refs/heads/feature", "", ["ubuntu-latest"])):
            with self.subTest(event=event, ref=ref):
                self.assertEqual(ns["runs_on_labels"](ro, event, ref, head, "unset"), want)

    def test_repository_preflight_takes_the_pool(self):
        # v1.65 (DS-10966, handbook #159): with CI_RUNNER_POOL unset preflight
        # is ubuntu-latest on every event, as in v1.64; with it `balanced` it
        # takes the v1.63 expression: bigdisk for a push to main and a
        # same-repository pull request, the main-only label on a push to main
        # when both main labels are set. A fork, a merge_group run and every
        # other event stay hosted. v1.66 (handbook issue 172, owner item 393 a):
        # a merge_group run takes bigdisk like a same-repository pull request,
        # and a push to main with both main labels set takes ubuntu-latest.
        ns = {}
        exec(policy_script().split("\nfiles = sorted(", 1)[0], ns)
        jobs = load(CI)["jobs"]
        # v1.90.0: the light-job text stands in front of the old expression; the
        # Runner labels step takes exactly that off before it reads the rest.
        light = ns["LIGHT"]
        self.assertTrue(jobs["preflight"]["runs-on"].startswith("${{ " + light))
        ro = jobs["preflight"]["runs-on"].replace(light, "", 1)
        self.assertIn("vars.CI_RUNNER_POOL == 'balanced'", ro)
        hosted = ["ubuntu-latest"]
        dells = ["self-hosted", "linux", "x64", "bigdisk"]
        main_only = ns["MAIN_ONLY"]
        ctx = (("push", "refs/heads/main", ""), ("pull_request", "refs/pull/1/merge", "o/r"),
               ("pull_request", "refs/pull/1/merge", "fork/r"), ("merge_group", "refs/heads/gh-readonly-queue/main/x", ""),
               ("schedule", "refs/heads/main", ""), ("workflow_dispatch", "refs/heads/main", ""),
               ("push", "refs/heads/feature", ""))
        for sel in ("unset", "set", "main", "main-set"):
            for event, ref, head in ctx:
                with self.subTest(sel=sel, event=event, ref=ref, head=head):
                    self.assertEqual(ns["runs_on_labels"](ro, event, ref, head, sel), hosted)
        for event, ref, head, want in (("push", "refs/heads/main", "", dells),
                                       ("pull_request", "refs/pull/1/merge", "o/r", dells),
                                       ("pull_request", "refs/pull/1/merge", "fork/r", hosted),
                                       ("merge_group", "refs/heads/gh-readonly-queue/main/x", "", dells),
                                       ("schedule", "refs/heads/main", "", hosted),
                                       ("push", "refs/heads/feature", "", hosted)):
            with self.subTest(sel="bal-unset", event=event, ref=ref, head=head):
                self.assertEqual(ns["runs_on_labels"](ro, event, ref, head, "bal-unset"), want)
        # v1.66 (handbook issue 172): with both main labels set, preflight on a push
        # to main takes ubuntu-latest and never reads the label value.
        self.assertEqual(ns["runs_on_labels"](ro, "push", "refs/heads/main", "", "bal-main"), hosted)
        self.assertNotEqual(main_only, hosted)
        with open(CI, encoding="utf-8") as f:
            text = f.read()
        code = [l for l in text.splitlines() if not l.lstrip().startswith("#")]
        # Only preflight's runs-on reads the pool, the light-job text aside.
        self.assertEqual(len([l for l in code if "runs-on:" in l and "CI_RUNNER_POOL" in l.replace(light, "")]), 1)
        self.assertEqual(len([l for l in code if light in l]), 6)
        bots = [s["env"]["BOT"] for s in jobs["preflight"]["steps"] if "BOT" in s.get("env", {})]
        self.assertEqual(len(bots), 1)
        self.assertTrue(bots[0].startswith("${{ github.server_url != 'https://github.com' && "), bots[0])

    def test_unread_pool_outside_preflight_is_refused(self):
        r = run_policy(job("${{ vars.CI_RUNNER_POOL == 'balanced' && 'bigdisk' || 'ubuntu-latest' }}", name="build"), "ci.yml")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("reads CI_RUNNER_POOL in its runs-on", r.stdout)

    def test_header_names_v1_91_2(self):
        # The file opens with the template's own one-line title and points at
        # its changelog, which holds every entry, newest first.
        with open(CI, encoding="utf-8") as f:
            self.assertEqual(f.readline(),
                             "# ci-template: v1.91.2 — canonical CI for all first-party Go repos.\n")
            self.assertIn("CHANGELOG-ci.md", f.readline())
        with open(os.path.join(os.path.dirname(CI), "CHANGELOG-ci.md"), encoding="utf-8") as f:
            lines = f.read().split("```text\n", 1)[1].splitlines()
        self.assertTrue(lines[0].startswith("# v1.91.2: "), lines[0])
        tops = [m.group(1) for m in (re.match(r"# (v1\.(?:8[6-9]|9\d)\.\d+)[: ]", l) for l in lines) if m]
        self.assertEqual(tops[:13], ["v1.91.2", "v1.91.1", "v1.91.0",
                                     "v1.90.0", "v1.89.2", "v1.89.1", "v1.89.0", "v1.88.0",
                                     "v1.87.0", "v1.86.3", "v1.86.2", "v1.86.1", "v1.86.0"])
        self.assertTrue(any(l.startswith("# v1.86.1 (owner order 12-11, ruling 1959") for l in lines))

    def test_merge_group_trigger_and_gate(self):
        # v1.64: a merge_group trigger (checks_requested), and CI Gate keeps
        # always() under merge_group. v1.67: a pull request keeps always()
        # only while CI_MERGE_QUEUE is not `true`; under the queue it takes
        # !cancelled().
        wf = load(CI)
        on = wf.get("on", wf.get(True))
        # test_ci_workflow_text.load keeps a flow list as its text.
        self.assertIn(on["merge_group"]["types"], (["checks_requested"], "[checks_requested]"))
        self.assertIn("((github.event_name == 'merge_group' || (startsWith(github.event_name, 'pull_request')"
                      " && vars.CI_MERGE_QUEUE != 'true')) && always() || !cancelled())", wf["jobs"]["ci-gate"]["if"])

    def test_main_group_is_per_event(self):
        # v1.61: a push to main gets its own group per commit, so a later push
        # never cancels an earlier main run; other main events stay per event.
        group = load(CI)["concurrency"]["group"]
        self.assertIn("github.ref == 'refs/heads/main' && github.event_name == 'push' && format('main-push-{0}', github.sha) ||", group)
        self.assertIn("github.ref == 'refs/heads/main' && format('main-{0}', github.event_name) ||", group)
        self.assertEqual(group.count("github.sha"), 1)
        # v1.81: a push, a merge_group entry and a schedule run are never
        # cancelled; every other event (a newer PR head) cancels the older run.
        self.assertEqual(load(CI)["concurrency"]["cancel-in-progress"],
                         "${{ github.event_name != 'push' && github.event_name != 'merge_group'"
                         " && github.event_name != 'schedule' }}")


def step_run(path, name):
    found = [s for job in load(path)["jobs"].values() for s in job.get("steps", [])
             if s.get("name") == name]
    if len(found) != 1:
        raise AssertionError("%s has %d steps named %r" % (path, len(found), name))
    return found[0]["run"]


FAKE_CURL = """#!/bin/sh
# Writes $FAKE_BODY to the -o file and prints $FAKE_CODE, as curl -w '%{http_code}' does.
while [ $# -gt 0 ]; do
  [ "$1" = -o ] && { shift; printf '%s' "$FAKE_BODY" > "$1"; }
  shift
done
printf '%s' "$FAKE_CODE"
"""

# The fake Actions API (after a "#!python" line): the first $FAKE_ROUTES
# entry [key, code, body] whose key is in the URL answers it, else a 404.
# Each URL goes to $FAKE_LOG; a token on the command line fails the call.
FAKE_API = r'''import json, os, sys
args = sys.argv[1:]
if any(os.environ["FAKE_TOKEN"] in a for a in args):
    sys.stderr.write("token on the curl command line\n")
    sys.exit(97)
out, url = args[args.index("-o") + 1], args[-1]
with open(os.environ["FAKE_LOG"], "a") as f:
    f.write(url + "\n")
code, body = 404, '{"message": "Not Found"}'
with open(os.environ["FAKE_ROUTES"]) as f:
    for key, c, b in json.load(f):
        if key in url:
            code, body = c, b
            break
with open(out, "w") as f:
    f.write(body)
sys.stdout.write(str(code))
'''
TOKEN = "<fake-token-0123456789>"
HOSTED_OUT = 'runner="ubuntu-latest"\nrunner_docker="ubuntu-latest"\n'
SELF_OUT = ('runner=["self-hosted","linux","x64","bigdisk"]\n'
            'runner_docker=["self-hosted","linux","x64","bigdisk-docker"]\n')
HOSTED_LABELS = ["ubuntu-latest"]
SH_BIGDISK = ["self-hosted", "linux", "x64", "bigdisk"]
SH_DOCKER = ["self-hosted", "linux", "x64", "bigdisk-docker"]


def jobj(run, status, labels):
    return {"run_id": run, "status": status, "labels": labels}


def runs(*ids, total=None):
    return json.dumps({"total_count": len(ids) if total is None else total,
                       "workflow_runs": [{"id": i} for i in ids]})


def jobs(*js, total=None):
    return json.dumps({"total_count": len(js) if total is None else total, "jobs": list(js)})


def pool(h=0, hq=0, s1=0, s1q=0, s2=0, s2q=0, extra=()):
    """Routes where run 101 holds h hosted jobs in progress and hq queued,
    s1/s1q bigdisk and s2/s2q bigdisk-docker; run 100 (this run) is listed,
    and its jobs are never asked for (the fake would answer 404)."""
    js = ([jobj(101, "in_progress", HOSTED_LABELS)] * h + [jobj(101, "queued", HOSTED_LABELS)] * hq
          + [jobj(101, "in_progress", SH_BIGDISK)] * s1 + [jobj(101, "queued", SH_BIGDISK)] * s1q
          + [jobj(101, "in_progress", SH_DOCKER)] * s2 + [jobj(101, "queued", SH_DOCKER)] * s2q
          + list(extra))
    return [["runs?status=queued", 200, runs()], ["runs?status=in_progress", 200, runs(100, 101)],
            ["runs/101/jobs", 200, jobs(*js)]]


@unittest.skipUnless(shutil.which("bash") and shutil.which("jq"), "needs bash and jq")
class OverflowShortList(unittest.TestCase):
    """ci-template v1.59 (ruling 1137, v1.54 step): the balanced runner pool
    falls back to the hosted default with a ::warning only on a failed call (a
    reply that is not 200, more than 1000 entries), and with a ::notice for a
    fork's head. A listing short of its total_count is a lower bound: counted,
    still chosen from, with a ::notice naming the shortfall (C8, C9, C12, C13)."""

    def select(self, event="push", head="", code="200", body='{"total_count": 0, "workflow_runs": []}',
               ref="refs/heads/main"):
        run = step_run(CI, "Balanced runner pool (ruling 1137)")
        with tempfile.TemporaryDirectory() as d:
            bindir = os.path.join(d, "bin")
            os.makedirs(bindir)
            curl = os.path.join(bindir, "curl")
            with open(curl, "w", encoding="utf-8") as f:
                f.write(FAKE_CURL)
            os.chmod(curl, 0o755)
            out = os.path.join(d, "out")
            env = dict(os.environ, PATH=bindir + os.pathsep + os.environ.get("PATH", ""),
                       SERVER="https://github.com", EVENT=event, HEAD_REPO=head, REPO="o/r", REF=ref,
                       API="https://api.github.com/repos/o/r/actions", RUN_ID="7", JOB_TOKEN="t",
                       HS="12", C1="2", C2="1", RUNNER_TEMP=d, GITHUB_OUTPUT=out,
                       FAKE_CODE=code, FAKE_BODY=body, POOL="balanced")
            r = subprocess.run(["bash", "-c", run], env=env, capture_output=True, text=True, timeout=60)
            with open(out, encoding="utf-8") as f:
                outputs = f.read()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout, outputs

    def assert_hosted(self, outputs):
        self.assertEqual(outputs, 'runner="ubuntu-latest"\nrunner_docker="ubuntu-latest"\n')

    # C8, C9, C12, C13 (v1.59, the template's testdata/runner-select-tests.py):
    # a list short of its total_count is a lower bound, counted and still
    # chosen from, with a ::notice; never hosted for it.

    def short(self, routes):
        out, outputs, _ = BalancedPool.balance(self, routes)
        self.assertNotIn("::warning::", out)
        return out, outputs

    def test_c8_short_run_list_is_a_lower_bound_still_chosen(self):
        out, outputs = self.short(
            [["runs?status=queued", 200, runs()],
             ["runs?status=in_progress&per_page=100&page=1", 200, runs(101, total=5)],
             ["runs?status=in_progress&per_page=100&page=2", 200, runs(total=5)],
             ["runs/101/jobs", 200, jobs(*[jobj(101, "in_progress", HOSTED_LABELS) for _ in range(10)])]])
        self.assertEqual(outputs, SELF_OUT, out)
        for s in ("::notice::", "1 of 5 entries", "lower bound", "hosted 10 of CI_HOSTED_SHARE=10"):
            self.assertIn(s, out)

    def test_c9_short_job_list_is_a_lower_bound_still_chosen(self):
        # v1.90.0: no self-hosted job is queued, so the lower bound still
        # picks the Dells, and the counted 10 hosted jobs are shown.
        out, outputs = self.short(
            pool(h=1)[:2] + [["runs/101/jobs?filter=latest&per_page=100&page=1", 200,
                              jobs(*[jobj(101, "in_progress", HOSTED_LABELS) for _ in range(10)], total=13)],
                             ["runs/101/jobs?filter=latest&per_page=100&page=2", 200, jobs(total=13)]])
        self.assertEqual(outputs, SELF_OUT, out)
        for s in ("::notice::", "runs/101/jobs?filter=latest: 10 of 13 entries", "lower bound",
                  "own runners free (v1.90.0)", "(hosted: 10 of 10, 0 queued)"):
            self.assertIn(s, out)

    def test_c12_short_queued_list_hosted_full_goes_self_hosted(self):
        # go-qrdb #1680: runs?status=queued gives 1 of 2 entries.
        out, outputs = self.short(
            [["runs?status=queued&per_page=100&page=1", 200, runs(101, total=2)],
             ["runs?status=queued&per_page=100&page=2", 200, runs(total=2)],
             ["runs?status=in_progress", 200, runs(100)],
             ["runs/101/jobs", 200, jobs(*[jobj(101, "queued", HOSTED_LABELS) for _ in range(10)])]])
        self.assertEqual(outputs, SELF_OUT, out)
        for s in ("::notice::", "runs?status=queued: 1 of 2 entries", "(hosted: 10 of 10, 10 queued)"):
            self.assertIn(s, out)
        self.assertNotIn("no complete run list", out)

    def test_c13_short_list_hosted_lower_goes_hosted_with_notice(self):
        out, outputs = self.short(
            [["runs?status=queued&per_page=100&page=1", 200, runs(101, total=2)],
             ["runs?status=queued&per_page=100&page=2", 200, runs(total=2)],
             ["runs?status=in_progress", 200, runs(100)],
             ["runs/101/jobs", 200, jobs(jobj(101, "in_progress", HOSTED_LABELS),
                                         *[jobj(101, "queued", SH_BIGDISK) for _ in range(5)])]])
        self.assertEqual(outputs, HOSTED_OUT, out)
        for s in ("::notice::", "1 of 2 entries", "hosted 1 of CI_HOSTED_SHARE=10", "hosted free (v1.90.0): 5 self-hosted queued"):
            self.assertIn(s, out)

    def test_more_than_1000_entries_goes_hosted_with_warning(self):
        out, outputs, _ = BalancedPool.balance(
            self, [["runs?status=queued", 200, runs(101, total=5000)],
                   ["runs?status=in_progress", 200, runs(100)]])
        self.assertIn("::warning::runner selection: the Actions API gave no complete run list", out)
        self.assertIn("more than 1000 entries", out)
        self.assert_hosted(outputs)

    def test_reply_not_200_goes_hosted_with_warning(self):
        out, outputs = self.select(code="503")
        self.assertIn("::warning::runner selection: the Actions API gave no complete run list", out)
        self.assertIn(": 503)", out)
        self.assert_hosted(outputs)

    def test_fork_head_takes_hosted_default_with_notice(self):
        for event in ("pull_request", "pull_request_target"):
            out, outputs = self.select(event=event, head="fork/r", code="503")
            self.assertIn("::notice::runner selection: this pull request's head repository is not this repository (a fork)", out)
            self.assertNotIn("::warning::", out)
            self.assert_hosted(outputs)

    def test_same_repository_head_reads_the_pool(self):
        out, outputs = self.select(event="pull_request", head="o/r")
        self.assertNotIn("::warning::", out)
        # v1.90.0: an idle repository takes its own runners.
        self.assertIn("::notice::runner selection: own runners free (v1.90.0): no self-hosted job of this "
                      "repository waits for the units this run would use (hosted: 0 of 12, 0 queued)", out)
        self.assertEqual(outputs, SELF_OUT, out)


@unittest.skipUnless(shutil.which("bash") and shutil.which("jq"), "needs bash and jq")
class BalancedPool(unittest.TestCase):
    """Codex round 1 P1 on #1042: the balancing decision itself, the template's
    testdata/runner-select-tests.py parts A, B and E mirrored. The step runs
    as the runner runs it, against a fake API that answers run and job lists
    by URL (run 100 is this run). Every test also asserts a case on the
    other side of its boundary, so an unconditional hosted pick fails it.
    v1.90.0: the choice follows the queues. No self-hosted job queued goes
    self-hosted, whatever the counts; one queued and no hosted one goes
    hosted; both queued take the shorter wait. PRIVATE is unset unless a case
    sets it, which reads as not public: hosted only below its share."""

    def balance(self, routes, hs="10", c1="10", c2="10", event="push", head="", ref="refs/heads/main",
                extra_env=None, rc=0):
        run = step_run(CI, "Balanced runner pool (ruling 1137)")
        with tempfile.TemporaryDirectory() as d:
            bindir = os.path.join(d, "bin")
            os.makedirs(bindir)
            curl = os.path.join(bindir, "curl")
            with open(curl, "w", encoding="utf-8") as f:
                f.write("#!" + sys.executable + "\n" + FAKE_API)
            os.chmod(curl, 0o755)
            paths = {k: os.path.join(d, k) for k in ("out", "log", "routes.json")}
            for k in ("out", "log"):
                open(paths[k], "w", encoding="utf-8").close()
            with open(paths["routes.json"], "w", encoding="utf-8") as f:
                json.dump(routes, f)
            env = dict(os.environ, PATH=bindir + os.pathsep + os.environ.get("PATH", ""),
                       SERVER="https://github.com", EVENT=event, HEAD_REPO=head, REPO="o/r", REF=ref,
                       API="https://api.github.com/repos/o/r/actions", RUN_ID="100", JOB_TOKEN=TOKEN,
                       HS=hs, C1=c1, C2=c2, RUNNER_TEMP=d, GITHUB_OUTPUT=paths["out"],
                       FAKE_ROUTES=paths["routes.json"], FAKE_LOG=paths["log"], FAKE_TOKEN=TOKEN, POOL="balanced")
            # v1.64: CI_RUNNER_POOL=balanced is the v1.63 selection every case
            # above tests; extra_env may set POOL to another value or to None
            # (unset).
            env.update(extra_env or {})
            env = {k: v for k, v in env.items() if v is not None}
            r = subprocess.run(["bash", "--noprofile", "--norc", "-eo", "pipefail", "-c", run],
                               env=env, capture_output=True, text=True, timeout=60)
            with open(paths["out"], encoding="utf-8") as f:
                outputs = f.read()
            with open(paths["log"], encoding="utf-8") as f:
                calls = f.read().splitlines()
        self.assertEqual(r.returncode, rc, r.stdout + r.stderr)
        self.assertNotIn(TOKEN, r.stdout + r.stderr)
        return r.stdout, outputs, calls

    def pick(self, routes, **kw):
        out, outputs, _ = self.balance(routes, **kw)
        self.assertNotIn("::warning::", out)
        self.assertIn(outputs, (HOSTED_OUT, SELF_OUT), out)
        return ("self" if outputs == SELF_OUT else "hosted"), out

    def assert_pick(self, want, routes, says=(), **kw):
        got, out = self.pick(routes, **kw)
        self.assertEqual(got, want, out)
        for s in says:
            self.assertIn(s, out)

    # V. ci-template v1.86.1 (owner order 12-11, ruling 1959; the template's
    # runner-select-tests.py parts V and T): CI_RUNNER_POOL is hosted,
    # self-hosted or balanced. Any other value, unset or empty included,
    # fails preflight with an ::error::, no output and no API call (v1.64
    # made it hosted). `balanced` is the selection every other case sets.

    QREF = "refs/heads/gh-readonly-queue/main/pr-1-0123456789abcdef0123456789abcdef01234567"

    def assert_v861_refused(self, pool_value, **kw):
        out, outputs, calls = self.balance(pool(h=9, s1=0), extra_env={"POOL": pool_value}, rc=1, **kw)
        self.assertEqual(outputs, "", out)
        self.assertIn("::error::runner selection: CI_RUNNER_POOL=", out)
        self.assertIn("is not hosted, self-hosted or balanced", out)
        self.assertEqual(calls, [], out)

    def test_v861_pool_unset_push_to_main_fails(self):
        self.assert_v861_refused(None)

    def test_v861_pool_empty_pull_request_fails(self):
        self.assert_v861_refused("", event="pull_request", head="o/r", ref="refs/pull/1/merge")

    def test_v861_pool_unset_merge_group_fails(self):
        self.assert_v861_refused(None, event="merge_group", ref=self.QREF)

    def test_v861_pool_other_value_fails(self):
        for v in ("selfhosted", "self_hosted", "Balanced", "balanced ", "HOSTED"):
            with self.subTest(pool=v):
                self.assert_v861_refused(v)

    def test_v861_hosted_runs_every_job_hosted_with_no_call(self):
        for kw in ({}, dict(event="pull_request", head="o/r", ref="refs/pull/1/merge"),
                   dict(event="merge_group", ref=self.QREF)):
            with self.subTest(**kw):
                out, outputs, calls = self.balance(pool(h=10, s1=0), extra_env={"POOL": "hosted"}, hs="", c1="", c2="", **kw)
                self.assertEqual(outputs, HOSTED_OUT, out)
                self.assertIn("CI_RUNNER_POOL=hosted", out)
                self.assertEqual(calls, [], out)

    def test_v861_self_hosted_runs_every_job_self_hosted_with_no_call(self):
        for kw in ({}, dict(event="pull_request", head="o/r", ref="refs/pull/1/merge")):
            with self.subTest(**kw):
                out, outputs, calls = self.balance(pool(h=0, s1=10, s2=10), extra_env={"POOL": "self-hosted"},
                                                   hs="", c1="", c2="", **kw)
                self.assertEqual(outputs, SELF_OUT, out)
                self.assertIn("CI_RUNNER_POOL=self-hosted", out)
                self.assertEqual(calls, [], out)
        # A fork's pull request stays hosted under self-hosted.
        out, outputs, calls = self.balance(pool(h=0), extra_env={"POOL": "self-hosted"}, event="pull_request", head="fork/r")
        self.assertEqual(outputs, HOSTED_OUT, out)
        self.assertEqual(calls, [], out)

    def test_v861_balanced_needs_its_caps(self):
        for kw in (dict(c1=""), dict(c2="0"), dict(hs="x")):
            with self.subTest(**kw):
                out, outputs, calls = self.balance(pool(h=10), rc=1, **kw)
                self.assertEqual(outputs, "", out)
                self.assertIn("::error::runner selection: CI_RUNNER_POOL=balanced needs", out)
                self.assertEqual(calls, [], out)

    def test_v64_balanced_keeps_the_v1_63_selection(self):
        out, outputs, _ = self.balance(pool(h=10, s1=0), extra_env={"POOL": "balanced"})
        self.assertEqual(outputs, SELF_OUT, out)
        self.assertNotIn("ci-template v1.64", out)

    # A. v1.90.0: a queued job is what shows a full pool. The run goes
    # self-hosted while no self-hosted job of the repository is queued, and
    # HS, C1 and C2 alone move no run.

    FREE = "own runners free (v1.90.0)"
    HFREE = "hosted free (v1.90.0)"
    SHARE = "hosted share used (v1.90.0): not a public repository"
    WAIT = "both pools wait (v1.90.0), the shorter wait"

    def test_self_hosted_outputs_are_the_two_label_lists(self):
        out, outputs, _ = self.balance(pool(h=10, s1=2, s2=2))
        self.assertEqual(outputs, 'runner=["self-hosted","linux","x64","bigdisk"]\n'
                                  'runner_docker=["self-hosted","linux","x64","bigdisk-docker"]\n')
        self.assertIn("::notice::runner selection: own runners free (v1.90.0): no self-hosted job of this repository "
                      "waits for the units this run would use (hosted: 10 of 10, 0 queued); this run's jobs run on "
                      "the Dells", out)

    def test_hosted_below_its_share_goes_hosted_only_when_a_self_hosted_job_waits(self):
        # A1, A2: v1.85.2 sent every one of these hosted, on H < HS alone.
        self.assert_pick("self", pool(h=2, s1=5), ["hosted 2 of CI_HOSTED_SHARE=10",
                         "bigdisk 5 of CI_SELF_HOSTED_BIGDISK=10", "bigdisk-docker 0 of CI_SELF_HOSTED_BIGDISK_DOCKER=10",
                         self.FREE])
        self.assert_pick("self", pool(h=9, s2=2), [self.FREE])
        self.assert_pick("hosted", pool(h=5, s1=2, s1q=1), ["::notice::runner selection: hosted free (v1.90.0): "
                         "1 self-hosted queued, the oldest for 0s, and no hosted job is queued"])
        self.assert_pick("hosted", pool(h=9, s2=2, s2q=1), [self.HFREE])

    def test_idle_repository_goes_self_hosted(self):
        # A3.
        self.assert_pick("self", pool(), ["hosted 0 of", "bigdisk 0 of", "bigdisk-docker 0 of", self.FREE,
                         "(hosted: 0 of 10, 0 queued)"])
        self.assert_pick("self", pool(h=3, s2=3), [self.FREE, "(hosted: 3 of 10, 0 queued)"])
        self.assert_pick("hosted", pool(s1q=1), [self.HFREE])

    def test_a_queued_self_hosted_job_marks_the_dells_full(self):
        # A4, A5: the units are shared, so one queued self-hosted job of this
        # repository fills the Dells however few are in progress.
        public = {"PRIVATE": "false"}
        self.assert_pick("hosted", pool(h=10, s2q=1), [self.HFREE], extra_env=public)
        self.assert_pick("hosted", pool(h=10, s1q=1), [self.HFREE], extra_env=public)
        self.assert_pick("hosted", pool(h=3, s1q=1), [self.HFREE, "1 self-hosted queued"])
        self.assert_pick("self", pool(h=10, s1=1), [self.FREE], extra_env=public)
        # A repository that is not public never passes its hosted share.
        self.assert_pick("self", pool(h=10, s1q=1), [self.SHARE, "hosted 10 of 10"])

    def test_c1_and_c2_are_printed_and_decide_nothing(self):
        # A6, A7: v1.85.2 held S2 plus the run's own jobs against C2.
        for c2 in ("10", "7", "1"):
            with self.subTest(c2=c2):
                self.assert_pick("self", pool(h=4, s2=6), ["bigdisk-docker 6 of CI_SELF_HOSTED_BIGDISK_DOCKER=" + c2,
                                 self.FREE], c2=c2)
                self.assert_pick("hosted", pool(h=4, s2=6, s2q=1), [self.HFREE], c2=c2)
        self.assert_pick("self", pool(h=4, s1=6), ["bigdisk 6 of CI_SELF_HOSTED_BIGDISK=1", self.FREE], c1="1")

    def test_run_d_is_not_read(self):
        # A8: v1.90.0 removed the knob; a value left in an environment moves nothing.
        self.assertNotIn("RUN_D", step_run(CI, "Balanced runner pool (ruling 1137)"))
        for run_d in (None, "", "x", "5", "999"):
            with self.subTest(run_d=run_d):
                self.assert_pick("self", pool(h=4, s2=9), ["bigdisk-docker 9 of CI_SELF_HOSTED_BIGDISK_DOCKER=10", self.FREE],
                                 extra_env={"RUN_D": run_d})

    def test_queued_jobs_count_with_in_progress_ones(self):
        # A9: both queues are shown, and queued hosted jobs count in H.
        self.assert_pick("self", pool(h=1, hq=3, s1=1, s1q=1, s2q=1), ["hosted 4 of", "(3 queued)",
                         "bigdisk 2 of", "bigdisk-docker 1 of", "(2 self-hosted queued)",
                         self.WAIT + ": self-hosted 0s (2 queued), hosted 0s (3 queued)"])
        self.assert_pick("self", pool(h=7, hq=3), ["hosted 10 of", "(3 queued)", self.FREE])
        self.assert_pick("self", pool(h=7, hq=3, s1q=1), ["hosted 10 of", self.SHARE])
        self.assert_pick("self", pool(h=7, hq=2, s1q=1), ["hosted 9 of", self.WAIT])

    def test_uncounted_jobs(self):
        # Completed, unlabelled and other self-hosted jobs, and a self-hosted
        # job naming a hosted image, count nowhere: with none of ours queued the
        # run goes self-hosted, a queued `release` job aside, and one short of
        # the hosted share a queued bigdisk job sends it hosted, which one of
        # them counted as hosted would stop.
        extra = ([jobj(101, "completed", SH_DOCKER) for _ in range(30)]
                 + [jobj(101, "in_progress", []) for _ in range(5)]
                 + [jobj(101, "queued", ["self-hosted", "linux", "x64", "release"])]
                 + [jobj(101, "in_progress", ["self-hosted", "ubuntu-latest"])])
        self.assert_pick("self", pool(h=10, extra=extra), ["hosted 10 of", "bigdisk 0 of", "bigdisk-docker 0 of", self.FREE])
        self.assert_pick("hosted", pool(h=9, s1q=1, extra=extra), ["hosted 9 of", "bigdisk 1 of", self.HFREE])

    def test_bigdisk_docker_job_counts_as_s2_only(self):
        both = [jobj(101, "in_progress", ["self-hosted", "bigdisk", "bigdisk-docker"])]
        self.assert_pick("self", pool(h=10, extra=both), ["bigdisk 0 of", "bigdisk-docker 1 of"])
        waits = [jobj(101, "queued", ["self-hosted", "bigdisk", "bigdisk-docker"])]
        self.assert_pick("hosted", pool(extra=waits), ["bigdisk 0 of", "bigdisk-docker 1 of", "(1 self-hosted queued)"])

    def test_this_runs_jobs_are_not_read(self):
        # Read, its own 50 queued jobs would send the run hosted.
        mine = [["runs/100/jobs", 200, jobs(*[jobj(100, "queued", SH_DOCKER) for _ in range(50)])]]
        out, outputs, calls = self.balance(pool(h=1) + mine)
        self.assertEqual(outputs, SELF_OUT, out)
        self.assertIn("bigdisk-docker 0 of", out)
        self.assertFalse([c for c in calls if "/runs/100/" in c], calls)

    def test_run_listed_twice_is_read_once(self):
        routes = [["runs?status=queued", 200, runs(101)], ["runs?status=in_progress", 200, runs(100, 101)],
                  ["runs/101/jobs", 200, jobs(*[jobj(101, "in_progress", HOSTED_LABELS) for _ in range(10)])]]
        out, outputs, calls = self.balance(routes)
        self.assertEqual(outputs, SELF_OUT, out)
        self.assertIn("hosted 10 of", out)
        self.assertEqual(len(calls), 3, calls)

    def test_second_page_is_read(self):
        routes = [["runs?status=queued", 200, runs()],
                  ["runs?status=in_progress&per_page=100&page=1", 200, runs(100, total=2)],
                  ["runs?status=in_progress&per_page=100&page=2", 200, runs(101, total=2)],
                  ["runs/101/jobs", 200, jobs(*[jobj(101, "in_progress", HOSTED_LABELS) for _ in range(10)])]]
        self.assert_pick("self", routes, ["hosted 10 of"])

    # B. full pools: a job waits for the units this run would use.

    def test_a_used_hosted_share_binds_a_private_repository_only(self):
        # The boundary H = HS, with one self-hosted job queued.
        waits = pool(h=10, s1=9, s2=5, s2q=1)
        self.assert_pick("self", waits, [self.SHARE, "hosted 10 of 10, so the run waits for its own runners (1 queued)"])
        self.assert_pick("self", waits, [self.SHARE], extra_env={"PRIVATE": "true"})
        self.assert_pick("hosted", waits, [self.HFREE], extra_env={"PRIVATE": "false"})
        self.assert_pick("hosted", pool(h=9, s1=9, s2=5, s2q=1), [self.HFREE])

    def test_a_full_count_alone_fills_no_pool(self):
        # v1.85.2 read S1 >= C1 or S2 >= C2 as full; the queue says it now.
        self.assert_pick("self", pool(h=9, s1=10, s2=10), [self.FREE])
        self.assert_pick("hosted", pool(h=9, s1=10, s2=10, s1q=1), [self.HFREE])

    def test_a_queued_job_of_either_kind_is_a_wait(self):
        for q in ({"s1q": 1}, {"s2q": 1}):
            with self.subTest(q=q):
                self.assert_pick("hosted", pool(h=9, **q), [self.HFREE, "1 self-hosted queued"])
        self.assert_pick("self", pool(h=9, s1=1, s2=1), [self.FREE])

    def test_both_waiting_shorter_wait_wins(self):
        # The wait decides, not the number of queued jobs.
        public = {"PRIVATE": "false"}
        hosted, own = aged("queued", HOSTED_LABELS, 300), aged("queued", SH_BIGDISK, 100)
        self.assert_pick("self", pool(h=6, s1=9, extra=[hosted, own, own, own]),
                         [self.WAIT, "(3 queued), hosted 3"], extra_env=public)
        hosted, own = aged("queued", HOSTED_LABELS, 100), aged("queued", SH_DOCKER, 300)
        self.assert_pick("hosted", pool(h=6, s1=9, extra=[hosted, hosted, hosted, own]),
                         [self.WAIT, "(1 queued), hosted 1"], extra_env=public)

    def test_both_waiting_the_older_of_the_two_kinds_counts(self):
        public = {"PRIVATE": "false"}
        hosted = aged("queued", HOSTED_LABELS, 200)
        for old, young in ((SH_BIGDISK, SH_DOCKER), (SH_DOCKER, SH_BIGDISK)):
            with self.subTest(old=old):
                self.assert_pick("hosted", pool(extra=[hosted, aged("queued", old, 400), aged("queued", young, 20)]),
                                 [self.WAIT, "(2 queued)"], extra_env=public)
        self.assert_pick("self", pool(extra=[hosted, aged("queued", SH_BIGDISK, 30), aged("queued", SH_DOCKER, 20)]),
                         [self.WAIT, "(2 queued)"], extra_env=public)

    def test_both_waiting_equal_waits_go_self_hosted(self):
        self.assert_pick("self", pool(h=2, hq=4, s1=12, s1q=1), [self.WAIT + ": self-hosted 0s (1 queued), hosted 0s (4 queued)"])

    # E. a fork's head stays hosted even where self-hosted would win.

    def test_fork_head_stays_hosted_where_self_hosted_wins(self):
        win = pool(h=10)   # no self-hosted job queued: the Dells
        self.assert_pick("self", win)
        self.assert_pick("self", win, event="pull_request", head="o/r")
        for event, head in (("pull_request", "fork/r"), ("pull_request", ""), ("pull_request_target", "fork/r")):
            with self.subTest(event=event, head=head):
                out, outputs, calls = self.balance(win, event=event, head=head)
                self.assertEqual(outputs, HOSTED_OUT, out)
                self.assertIn("::notice::runner selection: this pull request's head repository is not "
                              "this repository (a fork)", out)
                self.assertEqual(calls, [])

    # G. an event the self-hosted runners refuse (their job-started hook takes a
    # push to main and a same-repository pull request only): hosted, no call.

    def test_refused_event_stays_hosted_where_self_hosted_wins(self):
        win = pool(h=10)   # no self-hosted job queued: the Dells
        self.assert_pick("self", win, event="push", ref="refs/heads/main")
        for event, ref in (("schedule", "refs/heads/main"), ("workflow_dispatch", "refs/heads/main"),
                           ("push", "refs/heads/feature"), ("pull_request_target", "refs/heads/main")):
            with self.subTest(event=event, ref=ref):
                out, outputs, calls = self.balance(win, event=event, head="o/r", ref=ref)
                self.assertEqual(outputs, HOSTED_OUT, out)
                self.assertIn(f"::notice::runner selection: event {event} on {ref} is not a push to main, "
                              "a pull request or a merge queue run, which the self-hosted runners refuse", out)
                self.assertEqual(calls, [])

    def test_quiet_schedule_run_stays_hosted(self):
        out, outputs, calls = self.balance(pool(), event="schedule")
        self.assertEqual(outputs, HOSTED_OUT, out)
        self.assertEqual(calls, [])


def aged(status, labels, seconds):
    """A run 101 job created the given seconds ago, in the ISO 8601 form the
    step's jq fromdateiso8601 reads."""
    j = jobj(101, status, labels)
    j["created_at"] = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(time.time() - seconds))
    return j


MAIN_OUT = ('runner=["self-hosted","linux","x64","tfw-main"]\n'
            'runner_docker=["self-hosted","linux","x64","tfw-main-docker"]\n')


@unittest.skipUnless(shutil.which("bash") and shutil.which("jq"), "needs bash and jq")
class MainOnlyRunners(unittest.TestCase):
    """Codex round 1 P1 on #1237: the v1.63 main-only early return. A push to
    main with CI_MAIN_RUNNER_LABEL (ML) and CI_MAIN_RUNNER_LABEL_DOCKER (MLD)
    both set and valid takes those labels with no API call; any other event,
    an unset, empty or partial pair, or an invalid label balances as in v1.62.
    tfw-main and tfw-main-docker are made-up labels."""

    balance, pick, assert_pick = BalancedPool.balance, BalancedPool.pick, BalancedPool.assert_pick
    MAIN = {"ML": "tfw-main", "MLD": "tfw-main-docker"}

    def test_push_to_main_with_both_labels_makes_no_call(self):
        out, outputs, calls = self.balance(pool(h=1, s1=9, s1q=1), extra_env=self.MAIN)
        self.assertEqual(outputs, MAIN_OUT, out)
        self.assertEqual(calls, [])
        self.assertIn("::notice::runner selection: a push to main with CI_MAIN_RUNNER_LABEL=tfw-main"
                      " and CI_MAIN_RUNNER_LABEL_DOCKER=tfw-main-docker set", out)
        self.assertNotIn("::warning::", out)
        # The same pool without the labels counts and goes hosted.
        out, outputs, calls = self.balance(pool(h=1, s1=9, s1q=1))
        self.assertEqual(outputs, HOSTED_OUT, out)
        self.assertNotEqual(calls, [])

    def test_other_events_ignore_the_labels(self):
        for kw in ({"event": "pull_request", "ref": "refs/pull/1/merge", "head": "o/r"},
                   {"event": "push", "ref": "refs/heads/feature"}):
            with self.subTest(**kw):
                out, outputs, _ = self.balance(pool(h=10), extra_env=self.MAIN, **kw)
                self.assertNotIn("main-only", out)
                self.assertNotEqual(outputs, MAIN_OUT, out)

    def test_unset_empty_or_partial_labels_balance_silently(self):
        for env in ({}, {"ML": "", "MLD": ""}, {"ML": "tfw-main"}, {"MLD": "tfw-main-docker"},
                    {"ML": "tfw-main", "MLD": ""}):
            with self.subTest(env=env):
                out, outputs, calls = self.balance(pool(h=10), extra_env=env)
                self.assertEqual(outputs, SELF_OUT, out)
                self.assertNotEqual(calls, [])
                self.assertNotIn("::warning::", out)
                self.assertNotIn("main-only", out)

    def test_an_invalid_label_balances_with_a_warning(self):
        for name, env in (("CI_MAIN_RUNNER_LABEL", {"ML": "tfw_main", "MLD": "tfw-main-docker"}),
                          ("CI_MAIN_RUNNER_LABEL_DOCKER", {"ML": "tfw-main", "MLD": "Tfw-main"}),
                          ("CI_MAIN_RUNNER_LABEL", {"ML": "-tfw", "MLD": "tfw-main-docker"}),
                          ("CI_MAIN_RUNNER_LABEL", {"ML": "a" * 40, "MLD": "tfw-main-docker"}),
                          ("CI_MAIN_RUNNER_LABEL_DOCKER", {"ML": "tfw-main", "MLD": "x'y"})):
            with self.subTest(env=env):
                out, outputs, calls = self.balance(pool(h=10), extra_env=env)
                self.assertEqual(outputs, SELF_OUT, out)
                self.assertNotEqual(calls, [])
                self.assertIn("::warning::runner selection: %s=" % name, out)
                self.assertIn("balances as in v1.62", out)
        # 39 characters is the longest label; one character the shortest.
        out, outputs, calls = self.balance(pool(h=9), extra_env={"ML": "a" * 39, "MLD": "b"})
        self.assertIn('"%s"' % ("a" * 39), outputs, out)
        self.assertEqual(calls, [])


@unittest.skipUnless(shutil.which("bash") and shutil.which("jq"), "needs bash and jq")
class QueueRunnerLabel(unittest.TestCase):
    """ci-template v1.82 (the template's runner-select-tests.py part Q): on a
    merge_group run, CI_QUEUE_RUNNER_LABEL (QL) is appended to every
    self-hosted list beside its pool label (v1.68 replaced the pool label,
    with QL-docker for bigdisk-docker, which no runner carried); a push to main
    never takes it; unset or empty changes nothing, an invalid value changes
    nothing with a warning, and a pull request or a hosted pick never takes it."""

    balance = BalancedPool.balance
    QREF = BalancedPool.QREF
    QSELF_OUT = ('runner=["self-hosted","linux","x64","bigdisk","merge-queue"]\n'
                 'runner_docker=["self-hosted","linux","x64","bigdisk-docker","merge-queue"]\n')

    def test_q1_merge_group_appends_the_queue_label_to_the_pool(self):
        out, outputs, _ = self.balance(pool(h=10, s1=0), extra_env={"QL": "merge-queue"},
                                       event="merge_group", ref=self.QREF)
        self.assertEqual(outputs, self.QSELF_OUT, out)
        self.assertIn("a merge_group run; every self-hosted job of this run runs only on a runner with its"
                      " pool label and the queue runner label merge-queue", out)
        self.assertIn("ci-template v1.82", out)
        self.assertNotIn("merge-queue-docker", out + outputs)
        self.assertNotIn("ci-template v1.68", out)

    def test_q2_to_q8_push_to_main_unset_empty_or_pull_request_unchanged(self):
        # v1.68: a push to main never takes the queue label.
        pr = {"event": "pull_request", "head": "o/r", "ref": "refs/pull/1/merge"}
        for kw, env in (({"event": "merge_group", "ref": self.QREF}, {}),
                        ({"event": "merge_group", "ref": self.QREF}, {"QL": ""}),
                        ({}, {}), ({}, {"QL": ""}), ({}, {"QL": "merge-queue"}),
                        (pr, {}), (pr, {"QL": "merge-queue"})):
            with self.subTest(kw=kw, env=env):
                out, outputs, _ = self.balance(pool(h=10, s1=0), extra_env=env, **kw)
                self.assertEqual(outputs, SELF_OUT, out)
                self.assertNotIn("ci-template v1.82", out)

    def test_q9_a_hosted_pick_takes_no_label(self):
        # v1.89.0: a merge_group run goes hosted when a job that asks for the
        # queue label waited past OW and the hosted queue waits less.
        routes = pool(h=2, s1=5, extra=[aged("queued", SH_BIGDISK + ["merge-queue"], 120)])
        out, outputs, _ = self.balance(routes, extra_env={"QL": "merge-queue"}, event="merge_group", ref=self.QREF)
        self.assertEqual(outputs, HOSTED_OUT, out)
        self.assertIn("merge queue overflow (v1.89.0)", out)
        self.assertNotIn("ci-template v1.82", out)

    def test_q11_main_only_lists_never_take_the_label(self):
        # v1.68: v1.67 appended the queue label to the main-only lists, which
        # no runner matched; a push to main keeps them as they are.
        out, outputs, calls = self.balance(pool(h=9), extra_env={"ML": "m1", "MLD": "m1-docker", "QL": "merge-queue"})
        self.assertEqual(outputs, 'runner=["self-hosted","linux","x64","m1"]\n'
                                  'runner_docker=["self-hosted","linux","x64","m1-docker"]\n', out)
        self.assertEqual(calls, [])

    def test_q12_an_invalid_label_is_not_added(self):
        out, outputs, _ = self.balance(pool(h=10, s1=0), extra_env={"QL": 'bad","x'},
                                       event="merge_group", ref=self.QREF)
        self.assertEqual(outputs, SELF_OUT, out)
        self.assertIn("::warning::runner selection: CI_QUEUE_RUNNER_LABEL=", out)
        self.assertIn("is not a runner label", out)
        self.assertNotIn("runs only on the queue runner label", out)


@unittest.skipUnless(shutil.which("bash") and shutil.which("jq"), "needs bash and jq")
class QueueAgeOverflow(unittest.TestCase):
    """Codex round 1 P1 on #1237: the overflow by the age of the queue. Since
    ci-template v1.90.0 the age that sends a run hosted is no fixed OW (90 s):
    a queued self-hosted job sends it hosted while no hosted job is queued,
    and with both queued the pool whose oldest job waited less takes it, a tie
    self-hosted. A public repository does so whatever CI_HOSTED_SHARE says; a
    private one, or one whose PRIVATE is unset, stays self-hosted at its
    share. OW bounds the merge queue's own overflow alone (v1.89.0)."""

    balance, pick, assert_pick = BalancedPool.balance, BalancedPool.pick, BalancedPool.assert_pick
    PUBLIC = {"PRIVATE": "false", "OW": "90"}
    PRIVATE = {"PRIVATE": "true", "OW": "90"}
    FREE, HFREE, SHARE, WAIT = BalancedPool.FREE, BalancedPool.HFREE, BalancedPool.SHARE, BalancedPool.WAIT

    @staticmethod
    def win(*extra):
        """Hosted at its share (10 of 10), with one fresh queued hosted job
        for each queued self-hosted job in extra, so both pools wait."""
        q = sum(1 for j in extra if j["status"] == "queued" and "self-hosted" in j["labels"])
        return pool(h=10 - q, hq=q, s1=1, extra=extra)

    def test_old_bigdisk_queue_goes_hosted_in_a_public_repository(self):
        old = aged("queued", SH_BIGDISK, 700)
        self.assert_pick("hosted", self.win(old), [self.WAIT, "hosted 0s (1 queued)"], extra_env=self.PUBLIC)
        self.assert_pick("self", self.win(old), [self.SHARE], extra_env=self.PRIVATE)
        self.assert_pick("self", self.win(old), [self.SHARE], extra_env={"OW": "90"})

    def test_old_bigdisk_docker_queue_goes_hosted_in_a_public_repository(self):
        old = aged("queued", SH_DOCKER, 700)
        self.assert_pick("hosted", self.win(old), [self.WAIT, "hosted 0s (1 queued)"], extra_env=self.PUBLIC)
        self.assert_pick("self", self.win(old), [self.SHARE], extra_env=self.PRIVATE)

    def test_ow_does_not_bound_the_choice_outside_the_merge_queue(self):
        # v1.79 kept a wait within OW self-hosted; the shorter wait decides now.
        for labels in (SH_BIGDISK, SH_DOCKER):
            for age in (60, 120):
                with self.subTest(labels=labels, age=age):
                    self.assert_pick("hosted", self.win(aged("queued", labels, age)), [self.WAIT], extra_env=self.PUBLIC)
            with self.subTest(labels=labels, age=0):
                self.assert_pick("self", self.win(aged("queued", labels, -60)), [self.WAIT + ": self-hosted 0s"],
                                 extra_env=self.PUBLIC)

    def test_a_queued_self_hosted_job_with_no_hosted_queue_goes_hosted(self):
        young = aged("queued", SH_BIGDISK, 60)
        self.assert_pick("hosted", pool(h=10, s1=1, extra=[young]), [self.HFREE, "1 self-hosted queued"], extra_env=self.PUBLIC)
        self.assert_pick("hosted", pool(h=3, extra=[young]), [self.HFREE], extra_env=self.PRIVATE)
        self.assert_pick("self", pool(h=10, s1=1), [self.FREE], extra_env=self.PUBLIC)

    def test_the_oldest_queued_job_decides(self):
        waits = [aged("queued", SH_BIGDISK, 30), aged("queued", SH_BIGDISK, 60), aged("queued", HOSTED_LABELS, 90)]
        self.assert_pick("self", pool(extra=waits), [self.WAIT, "(2 queued)"], extra_env=self.PUBLIC)
        self.assert_pick("hosted", pool(extra=waits + [aged("queued", SH_BIGDISK, 120)]), [self.WAIT, "(3 queued)"],
                         extra_env=self.PUBLIC)

    def test_an_old_job_in_progress_is_no_wait(self):
        routes = pool(h=9, extra=[aged("in_progress", SH_BIGDISK, 5000), aged("queued", HOSTED_LABELS, 5000)])
        self.assert_pick("self", routes, [self.FREE, "oldest queued bigdisk 0s, bigdisk-docker 0s"],
                         extra_env=self.PUBLIC)
        # v1.86.1 held this against the bigdisk cap; no job waits for it, so
        # the run still goes self-hosted.
        routes = pool(h=9, s1=10, extra=[aged("queued", HOSTED_LABELS, 5000)])
        self.assert_pick("self", routes, [self.FREE], extra_env=self.PUBLIC)
        # An old hosted job in progress is no hosted wait either.
        routes = pool(extra=[aged("in_progress", HOSTED_LABELS, 5000), aged("queued", HOSTED_LABELS, 10),
                             aged("queued", SH_BIGDISK, 300)])
        self.assert_pick("hosted", routes, [self.WAIT, "hosted 1"], extra_env=self.PUBLIC)

    def test_a_used_hosted_share_still_takes_the_overflow(self):
        old = aged("queued", SH_BIGDISK, 700)
        self.assert_pick("hosted", pool(h=10, extra=[old]), [self.HFREE], extra_env=self.PUBLIC)
        self.assert_pick("self", pool(h=10, extra=[old]), [self.SHARE], extra_env=self.PRIVATE)

    def test_both_backlogged_take_the_shorter_wait(self):
        both = [aged("queued", SH_BIGDISK, 700), aged("queued", HOSTED_LABELS, 120)]
        self.assert_pick("hosted", pool(h=9, s2=2, extra=both), [self.WAIT], extra_env=self.PUBLIC)
        self.assert_pick("self", pool(h=9, s2=2, extra=both + [aged("queued", HOSTED_LABELS, 900)]), [self.WAIT],
                         extra_env=self.PUBLIC)


class PullRequestTarget(unittest.TestCase):
    """ci-template v1.51: every runs-on is also read under pull_request_target."""

    def test_self_hosted_only_under_pull_request_target_is_found(self):
        ro = OPEN + " github.event_name == 'pull_request_target' && 'bigdisk' || 'ubuntu-latest' }}"
        wf = job(ro).replace("on:\n  push:\n  pull_request:\n", "on:\n  pull_request_target:\n")
        r = run_policy(wf)
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("pull_request_target", r.stdout)

    def test_hosted_under_pull_request_target_passes(self):
        wf = job("ubuntu-latest").replace("on:\n  push:\n  pull_request:\n", "on:\n  pull_request_target:\n")
        r = run_policy(wf)
        self.assertEqual(r.returncode, 0, r.stdout)


class NightlyMisconfigAfterGate(unittest.TestCase):
    def steps(self):
        for job in load(SCANS)["jobs"].values():
            steps = job.get("steps", [])
            if any(s.get("name", "").startswith("Trivy misconfiguration scan") for s in steps):
                return steps
        raise AssertionError("scans.yml has no misconfiguration scan")

    def test_scans_run_after_a_failed_gate(self):
        steps = self.steps()
        gates = [i for i, s in enumerate(steps) if s.get("name", "").startswith("Trivy gate")]
        self.assertTrue(gates)
        scans = [s for s in steps[max(gates) + 1:] if s.get("name", "").startswith("Trivy misconfiguration scan")]
        self.assertEqual(len(scans), 2)
        ids = {s.get("id") for s in steps}
        for s in scans:
            with self.subTest(step=s["name"]):
                cond = str(s.get("if", ""))
                self.assertIn("!cancelled()", cond)
                needed = re.findall(r"steps\.([A-Za-z0-9_-]+)\.outcome == 'success'", cond)
                self.assertTrue(needed, "no scanner prerequisite in %r" % cond)
                for n in needed:
                    self.assertIn(n, ids)

    def test_gates_still_fail_the_job(self):
        for s in self.steps():
            if s.get("name", "").startswith("Trivy gate"):
                with self.subTest(step=s["name"]):
                    self.assertNotIn("continue-on-error", s)
                    self.assertNotIn("cancelled()", str(s.get("if", "")))
                    self.assertNotIn("always()", str(s.get("if", "")))


if __name__ == "__main__":
    unittest.main()
