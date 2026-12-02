#!/usr/bin/env python3
"""Checks on the CI verdict handling and nightly setup-go (#613, Codex round 2).

1. Every actions/setup-go step in nightly.yml names the nested lock files
   (xkms/go.sum, sdk/go/go.sum) as cache-dependency-path, or disables the
   cache: the repository has no root go.sum.
2. CI Gate fails on the preflight's `refused` verdict on every event, and the
   image, lint-gates and integration jobs start only on a `run` verdict.
3. The preflight guard step defines no function that nothing calls, and
   publishes no `proof` output.
4. ci-template v1.67 to v1.70 held runs: the hold step holds a draft or the
   needs-owner label (v1.69: the only hold label) on a pull_request run, the
   guard turns its reason into the `held` verdict, every job but CI Gate (and
   Signatures) skips on it, and CI Gate's `Report a held run (v1.70)` step
   passes a held run only when CI_MERGE_QUEUE is `true`, and fails it
   otherwise.

Run: python3 scripts/test_ci_verdict.py
"""

import os
import re
import subprocess
import tempfile
import unittest

from test_ci_workflow_text import load

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
CI = os.path.join(REPO, ".github", "workflows", "ci.yml")
NIGHTLY = os.path.join(REPO, ".github", "workflows", "nightly.yml")
LOCKS = ("xkms/go.sum", "sdk/go/go.sum")


def gate_script():
    steps = load(CI)["jobs"]["ci-gate"]["steps"]
    found = [s for s in steps if s.get("name") == "Fail closed on any non-success"]
    if len(found) != 1:
        raise AssertionError("CI Gate has %d fail-closed steps" % len(found))
    return found[0]["run"]


def run_gate(verdict, schedule="false", docs_only="false"):
    """Run CI Gate's script with every needed job green."""
    script = re.sub(r"\$\{\{ needs\.[a-z0-9-]+\.result \}\}", "success", gate_script())
    if "${{" in script:
        raise AssertionError("gate script has an unhandled expression")
    env = dict(os.environ, FULL_TIER="true", NIGHTLY="false", DRAFT="false",
               SCHEDULE=schedule, SCHEDULE_GUARD=verdict, DOCS_ONLY=docs_only,
               ESP32_CHANGED="false", ESP32_PR="true", OPTEE_CHANGED="false")
    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, "gate.sh")
        with open(path, "w", encoding="utf-8") as f:
            f.write(script)
        return subprocess.run(["bash", "--noprofile", "--norc", "-eo", "pipefail", path],
                              cwd=d, env=env, capture_output=True, text=True, timeout=60)


class NightlySetupGoCache(unittest.TestCase):
    def test_every_setup_go_names_the_lock_files(self):
        seen = 0
        for name, job in load(NIGHTLY)["jobs"].items():
            for s in job.get("steps", []):
                if not str(s.get("uses", "")).startswith("actions/setup-go@"):
                    continue
                seen += 1
                with self.subTest(job=name):
                    w = s.get("with") or {}
                    if w.get("cache") is False or str(w.get("cache")).lower() == "false":
                        continue
                    paths = str(w.get("cache-dependency-path", "")).split()
                    for lock in LOCKS:
                        self.assertIn(lock, paths)
                        self.assertTrue(os.path.isfile(os.path.join(REPO, lock)), lock)
        self.assertGreater(seen, 0, "nightly.yml has no setup-go step")


class GateRejectsRefused(unittest.TestCase):
    def test_refused_fails_on_every_event(self):
        for schedule in ("false", "true"):
            for docs_only in ("false", "true"):
                with self.subTest(schedule=schedule, docs_only=docs_only):
                    r = run_gate("refused", schedule, docs_only)
                    self.assertNotEqual(r.returncode, 0, r.stdout)
                    self.assertIn("refused", r.stdout)

    def test_run_passes(self):
        for schedule in ("false", "true"):
            with self.subTest(schedule=schedule):
                r = run_gate("run", schedule)
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_jobs_start_only_on_run(self):
        jobs = load(CI)["jobs"]
        for name in ("image", "lint-gates", "integration"):
            with self.subTest(job=name):
                cond = jobs[name]["if"]
                self.assertIn("needs.preflight.outputs.verdict == 'run'", cond)
                self.assertNotIn("github.event_name != 'schedule' || needs.preflight.outputs.verdict", cond)


class GuardHasNoDeadCode(unittest.TestCase):
    def guard(self):
        steps = load(CI)["jobs"]["preflight"]["steps"]
        found = [s for s in steps if s.get("id") == "guard"]
        self.assertEqual(len(found), 1)
        return found[0]["run"]

    def test_every_function_is_called(self):
        script = self.guard()
        code = "\n".join(l for l in script.splitlines() if not l.lstrip().startswith("#"))
        for fn in re.findall(r"^\s*([A-Za-z_][A-Za-z0-9_]*)\(\) \{", code, re.MULTILINE):
            with self.subTest(function=fn):
                calls = re.findall(r"(?<![A-Za-z0-9_$])%s(?![A-Za-z0-9_(])" % fn, code)
                self.assertGreater(len(calls), 0, "%s() is never called" % fn)

    def test_no_proof_output(self):
        outputs = load(CI)["jobs"]["preflight"]["outputs"]
        self.assertNotIn("proof", outputs)
        self.assertNotIn("proven", self.guard())



def gate_env():
    steps = load(CI)["jobs"]["ci-gate"]["steps"]
    return [s for s in steps if s.get("name") == "Fail closed on any non-success"][0]["env"]


def event_flag(expr, event):
    """An env value that only compares github.event_name, for one event."""
    body = re.fullmatch(r"\$\{\{ (.*) \}\}", str(expr).split(" #")[0].strip())
    if not body:
        raise AssertionError("not an expression: %r" % expr)
    terms = body.group(1).split(" || ")
    names = [re.fullmatch(r"github\.event_name == '([a-z_]+)'", t.strip()) for t in terms]
    if not all(names):
        raise AssertionError("not an event_name test: %r" % expr)
    return "true" if event in {m.group(1) for m in names} else "false"


PLATFORM = ("esp32-build", "esp32-qemu-test", "optee-stack", "optee")


def run_gate_on(event, skipped, esp32="false", optee="false"):
    """CI Gate's script for one event: jobs in skipped skip, all others pass."""
    def result(m):
        return "skipped" if m.group(1) in skipped else "success"
    script = re.sub(r"\$\{\{ needs\.([a-z0-9-]+)\.result \}\}", result, gate_script())
    env = gate_env()
    flags = {k: event_flag(env[k], event) for k in ("NIGHTLY", "SCHEDULE", "ESP32_PR", "PULL")}
    run_env = dict(os.environ, FULL_TIER="true", DRAFT="false", SCHEDULE_GUARD="run",
                   DOCS_ONLY="false", ESP32_CHANGED=esp32, OPTEE_CHANGED=optee, **flags)
    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, "gate.sh")
        with open(path, "w", encoding="utf-8") as f:
            f.write(script)
        return subprocess.run(["bash", "--noprofile", "--norc", "-eo", "pipefail", path],
                              cwd=d, env=run_env, capture_output=True, text=True, timeout=60)


class MergeGroupIsThePullRequestGate(unittest.TestCase):
    """#1348, Codex round 2 P1: a merge_group run (v1.64) skips the platform
    jobs exactly as a pull request does, and the gate must accept that."""

    def test_queue_run_with_no_platform_change_passes(self):
        r = run_gate_on("merge_group", set(PLATFORM) | {"row", "soak"})
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        for job in PLATFORM:
            self.assertIn("SKIP " + job, r.stdout)

    def test_queue_run_that_changed_esp32_must_build_it(self):
        r = run_gate_on("merge_group", set(PLATFORM) | {"row", "soak"}, esp32="true")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("FAIL esp32-build (skipped)", r.stdout)

    def test_queue_run_that_changed_optee_must_run_it(self):
        r = run_gate_on("merge_group", set(PLATFORM) | {"row", "soak"}, optee="true")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("FAIL optee (skipped)", r.stdout)

    def test_push_still_runs_every_platform_job(self):
        r = run_gate_on("push", set(PLATFORM) | {"row", "soak"})
        self.assertNotEqual(r.returncode, 0, r.stdout)
        for job in PLATFORM:
            self.assertIn("FAIL %s (skipped)" % job, r.stdout)

    def test_platform_jobs_run_on_a_queue_run_that_changed_their_paths(self):
        jobs = load(CI)["jobs"]
        for job, out in (("esp32-build", "esp32"), ("optee-stack", "optee"), ("optee", "optee")):
            with self.subTest(job=job):
                self.assertIn("((github.event_name == 'pull_request' || github.event_name == 'merge_group')"
                              " && needs.preflight.outputs.%s == 'true')" % out, str(jobs[job]["if"]))

    def test_preflight_diffs_a_queue_run(self):
        steps = {s.get("id"): s for s in load(CI)["jobs"]["preflight"]["steps"]}
        for sid in ("esp32", "optee"):
            with self.subTest(step=sid):
                s = steps[sid]
                self.assertIn("github.event.merge_group.base_sha", str(s["env"]["BASE"]))
                self.assertIn("github.event.merge_group.head_sha", str(s["env"]["HEAD"]))
                self.assertIn('[ "$EVENT" = merge_group ]', s["run"])
        depth = [s for s in load(CI)["jobs"]["preflight"]["steps"]
                 if str(s.get("uses", "")).startswith("actions/checkout@")][0]["with"]["fetch-depth"]
        self.assertIn("github.event_name == 'merge_group'", str(depth))



def preflight_step(sid):
    found = [s for s in load(CI)["jobs"]["preflight"]["steps"] if s.get("id") == sid]
    if len(found) != 1:
        raise AssertionError("preflight has %d steps with id %s" % (len(found), sid))
    return found[0]


def run_step(script, env):
    with tempfile.TemporaryDirectory() as d:
        out = os.path.join(d, "out")
        open(out, "w").close()
        r = subprocess.run(["bash", "--noprofile", "--norc", "-eo", "pipefail", "-c", script],
                           cwd=d, env=dict(os.environ, RUNNER_TEMP=d, GITHUB_OUTPUT=out, **env),
                           capture_output=True, text=True, timeout=60)
        with open(out, encoding="utf-8") as f:
            outputs = dict(l.split("=", 1) for l in f.read().splitlines() if "=" in l)
    return r, outputs


class HeldPullRequestRun(unittest.TestCase):
    """ci-template v1.67 (1), v1.69 and v1.70: held pull request runs."""

    def hold(self, draft="false", labels="[]"):
        # Off github.com the step reads the event payload only (no API call).
        step = preflight_step("hold")
        self.assertEqual(step["if"], "${{ github.event_name == 'pull_request' }}")
        r, out = run_step(step["run"], {"SERVER": "https://forge.example", "PR_API": "", "JOB_TOKEN": "",
                                        "EV_DRAFT": draft, "EV_LABELS": labels,
                                        "HOLD_LABELS": step["env"]["HOLD_LABELS"]})
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return out.get("reason", "")

    def test_hold_reasons(self):
        self.assertEqual(self.hold(), "")
        self.assertEqual(self.hold(labels='["code-review", "task:ready"]'), "")
        self.assertEqual(self.hold(draft="true"), "draft")
        self.assertEqual(self.hold(labels='["needs-owner"]'), "label needs-owner")
        # v1.69: the owner abolished do-not-finish and needs-coordinator.
        for label in ("needs-coordinator", "do-not-finish"):
            with self.subTest(label=label):
                self.assertEqual(self.hold(labels='["%s"]' % label), "")
        self.assertEqual(self.hold(draft="true", labels='["needs-owner"]'), "draft, label needs-owner")

    def guard(self, event, hold):
        env = {"EVENT": event, "SERVER": "https://github.com", "REF": "refs/pull/1/merge",
               "HEAD_REF": "row/1-x", "RUNS_API": "", "JOB_TOKEN": "", "BOT": "", "HOLD": hold}
        r, out = run_step(preflight_step("guard")["run"], env)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return out.get("verdict")

    def test_guard_holds_a_pull_request_only(self):
        self.assertEqual(self.guard("pull_request", "draft"), "held")
        self.assertEqual(self.guard("pull_request", ""), "run")
        self.assertEqual(self.guard("merge_group", "draft"), "run")

    def test_every_later_preflight_step_skips_on_held(self):
        steps = load(CI)["jobs"]["preflight"]["steps"]
        ids = [s.get("id") for s in steps]
        later = steps[ids.index("guard") + 1:]
        self.assertGreater(len(later), 0)
        for s in later:
            with self.subTest(step=s.get("name") or s.get("uses")):
                self.assertIn("steps.guard.outputs.verdict != 'held'", str(s.get("if")))
        self.assertNotIn("if", load(CI)["jobs"]["preflight"])

    def gate_steps(self):
        steps = load(CI)["jobs"]["ci-gate"]["steps"]
        held = [x for x in steps if x.get("id") == "held"]
        self.assertEqual(len(held), 1)
        self.assertIs(steps[0], held[0], "the held step is CI Gate's first step")
        return held[0], [x for x in steps if x.get("name") == "Fail closed on any non-success"][0]

    def test_held_step_runs_on_a_held_pull_request_run_only(self):
        held, fail = self.gate_steps()
        self.assertEqual(held["name"], "Report a held run (v1.70)")
        self.assertEqual(held["if"], "${{ github.event_name == 'pull_request' && needs.preflight.result == 'success'"
                                     " && needs.preflight.outputs.verdict == 'held' }}")
        self.assertEqual(fail["if"], "${{ steps.held.outcome == 'skipped' }}")
        self.assertNotIn("HELD", fail["run"])

    def report(self, merge_queue):
        held, _ = self.gate_steps()
        r, _ = run_step(held["run"], {"HOLD_REASON": "label needs-owner", "MERGE_QUEUE": merge_queue})
        return r

    def test_held_run_passes_only_under_the_merge_queue(self):
        r = self.report("true")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("HELD label needs-owner", r.stdout)
        for mq in ("", "false", "TRUE"):
            with self.subTest(merge_queue=mq):
                r = self.report(mq)
                self.assertNotEqual(r.returncode, 0, r.stdout)
                self.assertIn("CI Gate is not success", r.stdout)

    def test_held_verdict_reaching_the_fail_closed_step_fails(self):
        # v1.70: preflight failed with a held verdict; every job skipped.
        def result(m):
            return "failure" if m.group(1) == "preflight" else "skipped"
        script = re.sub(r"\$\{\{ needs\.([a-z0-9-]+)\.result \}\}", result, gate_script())
        env = dict(FULL_TIER="false", NIGHTLY="false", DRAFT="false", SCHEDULE="false",
                   SCHEDULE_GUARD="held", DOCS_ONLY="", ESP32_CHANGED="", ESP32_PR="true",
                   OPTEE_CHANGED="", PULL="true")
        r, _ = run_step(script, env)
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertNotIn("HELD", r.stdout)


if __name__ == "__main__":
    unittest.main()
