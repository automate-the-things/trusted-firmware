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
5. On github.com the hold step reads the live PR (a fake curl): live draft
   and labels replace the event's, a conflict holds, `unknown` is read again
   twice, and a failed read lets the event payload decide with no conflict
   check.

Run: python3 scripts/test_ci_verdict.py
"""

import json
import os
import re
import subprocess
import sys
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
    flags = {k: event_flag(env[k], event) for k in ("NIGHTLY", "SCHEDULE", "ESP32_PR", "PULL",
                                                       "ESP32_QUEUE", "ESP32_PUSH")}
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

    def test_push_still_runs_every_platform_job_but_esp32_qemu(self):
        # #1368: esp32-qemu-test moved from the push to the merge queue.
        r = run_gate_on("push", set(PLATFORM) | {"row", "soak"})
        self.assertNotEqual(r.returncode, 0, r.stdout)
        for job in PLATFORM:
            if job == "esp32-qemu-test":
                self.assertIn("SKIP esp32-qemu-test", r.stdout)
            else:
                self.assertIn("FAIL %s (skipped)" % job, r.stdout)

    def test_queue_run_that_changed_esp32_must_run_its_qemu_test(self):
        # #1368: a queue run that touched an ESP32 path fails on a skipped,
        # failed or cancelled esp32-qemu-test; esp32-build ran.
        r = run_gate_on("merge_group", {"esp32-qemu-test", "row", "soak"}, esp32="true")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("FAIL esp32-qemu-test (skipped)", r.stdout)
        for result in ("failure", "cancelled"):
            with self.subTest(result=result):
                script = gate_script().replace("${{ needs.esp32-qemu-test.result }}", result)
                env = gate_env()
                flags = {k: event_flag(env[k], "merge_group")
                         for k in ("NIGHTLY", "SCHEDULE", "ESP32_PR", "PULL", "ESP32_QUEUE", "ESP32_PUSH")}
                script = re.sub(r"\$\{\{ needs\.[a-z0-9-]+\.result \}\}", "success", script)
                r, _ = run_step(script, dict(FULL_TIER="true", DRAFT="false", SCHEDULE_GUARD="run",
                                             DOCS_ONLY="false", ESP32_CHANGED="true",
                                             OPTEE_CHANGED="false", **flags))
                self.assertNotEqual(r.returncode, 0, r.stdout)
                self.assertIn("FAIL esp32-qemu-test (%s)" % result, r.stdout)

    def test_pull_request_and_push_pass_a_skipped_qemu_test(self):
        for event in ("pull_request", "push"):
            with self.subTest(event=event):
                r = run_gate_on(event, {"esp32-qemu-test", "row", "soak"}, esp32="true",
                                optee="true")
                self.assertIn("SKIP esp32-qemu-test", r.stdout)
                self.assertNotIn("FAIL esp32-qemu-test", r.stdout)

    def test_nightly_fails_a_skipped_qemu_test(self):
        r = run_gate_on("workflow_dispatch", {"esp32-qemu-test"})
        self.assertIn("FAIL esp32-qemu-test (skipped)", r.stdout)

    def test_qemu_test_runs_in_the_queue_not_on_push(self):
        # #1368: evaluate the job's if: per event.
        evaluate, truthy = expression_evaluator()
        cond = str(load(CI)["jobs"]["esp32-qemu-test"]["if"]).split(" }}")[0] + " }}"

        def runs(event, esp32="true"):
            ctx = {"github": {"event_name": event, "event": {}},
                   "needs": {"image": {"result": "success", "outputs": {"built": "true"}},
                             "preflight": {"result": "success",
                                           "outputs": {"esp32": esp32, "verdict": "run"}}}}
            return truthy(evaluate(cond, ctx)[0])
        self.assertTrue(runs("merge_group"))
        self.assertFalse(runs("merge_group", esp32="false"))
        self.assertFalse(runs("push"))
        self.assertFalse(runs("pull_request"))
        self.assertTrue(runs("schedule", esp32="false"))
        self.assertTrue(runs("workflow_dispatch", esp32="false"))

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
        # The job itself runs on every held run; its only `if:` (v1.70) skips
        # an `unlabeled` run of any label but needs-owner.
        self.assertEqual(load(CI)["jobs"]["preflight"].get("if"),
                         "${{ github.event.action != 'unlabeled' || github.event.label.name == 'needs-owner' }}")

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



# The fake GitHub PR read for the hold step: each curl call answers with the
# next [code, body] of $FAKE_REPLIES (a code of "exit" makes curl fail), and
# logs its URL; a token on the command line fails the call.
FAKE_PR_CURL = r"""import json, os, sys
args = sys.argv[1:]
if any(os.environ["FAKE_TOKEN"] in a for a in args):
    sys.stderr.write("token on the curl command line\n")
    sys.exit(97)
with open(os.environ["FAKE_LOG"], "a") as f:
    f.write("curl " + args[-1] + "\n")
with open(os.environ["FAKE_REPLIES"]) as f:
    replies = json.load(f)
n = sum(1 for l in open(os.environ["FAKE_LOG"]) if l.startswith("curl "))
code, body = replies[min(n, len(replies)) - 1]
if code == "exit":
    sys.exit(7)
with open(args[args.index("-o") + 1], "w") as f:
    f.write(body)
sys.stdout.write(str(code))
"""
FAKE_SLEEP = """#!/bin/sh
echo "sleep $*" >> "$FAKE_LOG"
"""
PR_API = "https://api.github.com/repos/o/r/pulls/1"
HOLD_TOKEN = "<fake-token-0123456789>"


def pr(draft=False, labels=(), state="clean"):
    return json.dumps({"draft": draft, "labels": [{"name": l} for l in labels], "mergeable_state": state})


class HeldLivePullRequestRead(unittest.TestCase):
    """ci-template v1.67 hold step on github.com: it reads the live PR (draft,
    labels, mergeable_state) through the API, reads `unknown` again twice,
    and on a reply that is not 200 lets the event payload decide with no
    conflict check. Codex round 2 on #1356: these paths had no test."""

    def hold(self, replies, draft="false", labels="[]"):
        step = preflight_step("hold")
        with tempfile.TemporaryDirectory() as d:
            bindir = os.path.join(d, "bin")
            os.makedirs(bindir)
            for name, text in (("curl", "#!" + sys.executable + "\n" + FAKE_PR_CURL), ("sleep", FAKE_SLEEP)):
                path = os.path.join(bindir, name)
                with open(path, "w", encoding="utf-8") as f:
                    f.write(text)
                os.chmod(path, 0o755)
            log, rp = os.path.join(d, "log"), os.path.join(d, "replies.json")
            open(log, "w").close()
            with open(rp, "w", encoding="utf-8") as f:
                json.dump(replies, f)
            r, out = run_step(step["run"], {
                "PATH": bindir + os.pathsep + os.environ.get("PATH", ""),
                "SERVER": "https://github.com", "PR_API": PR_API, "JOB_TOKEN": HOLD_TOKEN,
                "EV_DRAFT": draft, "EV_LABELS": labels, "HOLD_LABELS": step["env"]["HOLD_LABELS"],
                "FAKE_LOG": log, "FAKE_REPLIES": rp, "FAKE_TOKEN": HOLD_TOKEN})
            with open(log, encoding="utf-8") as f:
                calls = f.read().splitlines()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertNotIn(HOLD_TOKEN, r.stdout + r.stderr)
        return out.get("reason", ""), calls, r.stdout

    def test_live_labels_and_draft_replace_the_event_payload(self):
        # A rerun after needs-owner came off: the event still carries it.
        reason, calls, _ = self.hold([[200, pr()]], draft="true", labels='["needs-owner"]')
        self.assertEqual(reason, "")
        self.assertEqual(calls, ["curl " + PR_API])
        reason, _, _ = self.hold([[200, pr(labels=["needs-owner", "ci"])]])
        self.assertEqual(reason, "label needs-owner")
        reason, _, _ = self.hold([[200, pr(draft=True)]])
        self.assertEqual(reason, "draft")
        reason, _, _ = self.hold([[200, pr(labels=["needs-coordinator", "do-not-finish"])]])
        self.assertEqual(reason, "")

    def test_a_conflict_with_the_base_is_held(self):
        reason, _, out = self.hold([[200, pr(state="dirty")]])
        self.assertEqual(reason, "conflicts with the base (mergeable_state dirty)")
        self.assertIn("::notice::held:", out)
        reason, _, _ = self.hold([[200, pr(draft=True, labels=["needs-owner"], state="dirty")]])
        self.assertEqual(reason, "draft, conflicts with the base (mergeable_state dirty), label needs-owner")

    def test_unknown_is_read_again_twice(self):
        u = [200, pr(state="unknown")]
        reason, calls, _ = self.hold([u, u, [200, pr(state="dirty")]])
        self.assertEqual(reason, "conflicts with the base (mergeable_state dirty)")
        self.assertEqual(calls, ["curl " + PR_API, "sleep 5", "curl " + PR_API, "sleep 5", "curl " + PR_API])
        reason, calls, _ = self.hold([u, [200, pr()]])
        self.assertEqual(reason, "")
        self.assertEqual(len([c for c in calls if c.startswith("curl ")]), 2)
        # Three unknowns: no conflict is assumed, and no fourth read.
        reason, calls, out = self.hold([u, u, u, [200, pr(state="dirty")]])
        self.assertEqual(reason, "")
        self.assertEqual(len([c for c in calls if c.startswith("curl ")]), 3)
        self.assertIn("mergeable_state: unknown", out)

    def test_a_failed_read_lets_the_event_decide_without_a_conflict_check(self):
        for reply in ([500, '{"message": "boom"}'], [404, "{}"], ["exit", ""]):
            with self.subTest(reply=reply[0]):
                reason, calls, out = self.hold([reply, [200, pr(state="dirty")]])
                self.assertEqual(reason, "")
                self.assertEqual(len(calls), 1)
                self.assertIn("::warning::the PR read got HTTP", out)
                self.assertIn("mergeable_state: not read", out)
                reason, _, _ = self.hold([reply], draft="true", labels='["needs-owner"]')
                self.assertEqual(reason, "draft, label needs-owner")


def expression_evaluator():
    """The GitHub expression evaluator of the vendored code-review v5.12.10
    suite (scripts/testdata), loaded without running its checks."""
    path = os.path.join(HERE, "testdata", "code-review-v51210-tests.py")
    with open(path, encoding="utf-8") as f:
        text = f.read().rstrip()
    if not text.endswith("\nmain()"):
        raise AssertionError("code-review-v51210-tests.py no longer ends in main()")
    ns = {"__name__": "v51210", "__file__": path}
    saved = sys.argv[:]
    sys.argv = [path, os.path.join(REPO, ".github", "workflows", "code-review.yml")]
    try:
        exec(compile(text[:-len("main()")], path, "exec"), ns)
    finally:
        sys.argv = saved
    return ns["evaluate"], ns["truthy"]


class NeedsOwnerRestartTests(unittest.TestCase):
    """Codex round 4 P1 on #1356: removing needs-owner restarts a held CI run;
    removing any other label starts nothing and cancels nothing."""

    OTHER = ("ci", "task:ready", "task:in-progress", "code-review", "ci:full", "dept:software")

    @classmethod
    def setUpClass(cls):
        cls.wf = load(CI)
        evaluate, truthy = expression_evaluator()
        cls.evaluate, cls.truthy = staticmethod(evaluate), staticmethod(truthy)

    def ctx(self, action, label=None):
        event = {"action": action, "pull_request": {"number": 7, "draft": False, "labels": []}}
        if label is not None:
            event["label"] = {"name": label}
        return {"github": {"workflow": "CI", "event_name": "pull_request", "ref": "refs/pull/7/merge",
                           "sha": "a" * 40, "run_id": 4242, "server_url": "https://github.com",
                           "repository": "o/r", "event": event},
                "vars": {"CI_MERGE_QUEUE": ""}, "needs": {}}

    def value(self, expr, ctx):
        expr = str(expr).strip()
        if not (expr.startswith("${{") and expr.endswith("}}")) or expr.count("${{") != 1:
            return expr
        return self.evaluate(expr, ctx)[0]

    def group(self, ctx):
        g = self.wf["concurrency"]["group"]
        prefix = "${{ github.workflow }}-"
        self.assertTrue(g.startswith(prefix), g)
        return "CI-" + str(self.evaluate(g[len(prefix):], ctx)[0])

    def ran(self, ctx):
        """Jobs that start: a job runs when its `if:` holds and, unless the
        `if:` checks status (always(), cancelled()), every need ran. A
        skipped job's outputs read empty."""
        jobs = self.wf["jobs"]
        ran = {}

        def run(j):
            if j in ran:
                return ran[j]
            needs = jobs[j].get("needs") or []
            if isinstance(needs, str):
                needs = [n.strip() for n in needs.split("#", 1)[0].strip().strip("[]").split(",") if n.strip()]
            for n in needs:
                run(n)
            cond = str(jobs[j].get("if", "")).strip()
            if cond.startswith("${{") and "}}" in cond:
                cond = cond[:cond.rindex("}}") + 2]
            status = re.search(r"\b(always|cancelled|failure)\(\)", cond) is not None
            c = dict(ctx, needs={n: {"result": "success" if ran[n] else "skipped", "outputs": {}} for n in needs})
            ok = (status or all(ran[n] for n in needs)) and (not cond or self.truthy(self.evaluate(
                cond if cond.startswith("${{") else "${{ " + cond + " }}", c)[0]))
            ran[j] = bool(ok)
            return ran[j]
        for j in jobs:
            run(j)
        return ran

    def test_pull_request_takes_unlabeled(self):
        on = self.wf.get("on", self.wf.get(True))
        self.assertIn("unlabeled", on["pull_request"]["types"])

    def test_needs_owner_removed_restarts_the_pr_run(self):
        sync = self.group(self.ctx("synchronize"))
        restart = self.ctx("unlabeled", "needs-owner")
        self.assertEqual(self.group(restart), sync, "the restart joins (and supersedes) the PR's held run")
        ran = self.ran(restart)
        self.assertTrue(ran["preflight"], ran)
        self.assertTrue(ran["ci-gate"], ran)
        self.assertEqual(self.value(self.wf["jobs"]["ci-gate"]["name"], restart), "CI Gate")

    def test_another_label_removed_starts_nothing_and_cancels_nothing(self):
        sync = self.group(self.ctx("synchronize"))
        for label in self.OTHER:
            c = self.ctx("unlabeled", label)
            g = self.group(c)
            self.assertNotEqual(g, sync, f"{label} removed: the run must not join the PR's group")
            self.assertIn("4242", g, f"{label} removed: the group is the run's own")
            ran = self.ran(c)
            self.assertFalse(any(ran.values()), f"{label} removed: no job runs ({ran})")
            self.assertNotEqual(self.value(self.wf["jobs"]["ci-gate"]["name"], c), "CI Gate",
                                f"{label} removed: the skipped gate never posts the required CI Gate context")

    def test_other_events_keep_their_group_and_jobs(self):
        c = self.ctx("synchronize")
        self.assertEqual(self.group(c), "CI-refs/pull/7/merge")
        self.assertEqual(self.value(self.wf["jobs"]["ci-gate"]["name"], c), "CI Gate")
        self.assertTrue(self.ran(c)["preflight"])


if __name__ == "__main__":
    unittest.main()
