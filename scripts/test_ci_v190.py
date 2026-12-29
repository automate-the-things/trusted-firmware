#!/usr/bin/env python3
"""ci-template v1.86.2 to v1.90.0 in ci.yml and its companion workflows.

The cases run the workflow's own text: the scope step in a git clone, the
jobs' `if:` and `runs-on` through the expression evaluator, CI Gate's script
and the download record step under bash, the runner choice against a fake API.

1. v1.87.0: a push to main that changes documentation only runs the docs
   checks and passes CI Gate. A push that also changes code, and one whose
   comparison cannot be read, runs every job, and CI Gate fails when one of
   them skips. codeql.yml, signatures.yml and toolchain-image.yml ignore the
   same paths on a push to main and on no other event.
2. v1.86.2 and v1.86.3: every artifact download has a time limit and one
   retry, and only the OP-TEE build, which no registry holds, fails its job
   when both fail.
3. v1.90.0 and v1.88.0: with CI_LIGHT_RUNNER and CI_PR_RUNNER_LABEL unset
   each job's runs-on is what it was before them.
4. v1.90.0: RUN_D, the fixed job count of a run, is gone.

Run: python3 scripts/test_ci_v190.py
"""

import ast
import glob
import os
import re
import subprocess
import tempfile
import unittest

import test_ci_runner_expr as runner
import test_ci_verdict as verdict
from test_ci_workflow_text import load

HERE = os.path.dirname(os.path.abspath(__file__))
WORKFLOWS = os.path.join(os.path.dirname(HERE), ".github", "workflows")
CI = os.path.join(WORKFLOWS, "ci.yml")
COMPANIONS = ("codeql.yml", "signatures.yml", "toolchain-image.yml")
OPEN = "$" "{{"
GITHUB = "https://github.com"
MAIN = "refs/heads/main"
QUEUE_REF = "refs/heads/gh-readonly-queue/main/pr-1-" + "0" * 40
EVALUATE, TRUTHY = verdict.expression_evaluator()

# The jobs of a push to main: all of them, and those of a docs-only push.
PUSH_JOBS = {"preflight", "toolchain", "image", "unit", "lint", "cortex-m", "esp32-image", "esp32-build",
             "esp32-qemu-test", "optee-stack", "optee", "lint-gates", "integration-image", "integration",
             "publish-integration-image", "signatures", "template-harness", "ci-gate"}
DOCS_PUSH_JOBS = {"preflight", "image", "lint-gates", "signatures", "ci-gate"}


def evaluate(text, ctx):
    """A YAML value: an expression evaluated, or its text."""
    text = str(text).strip()
    return EVALUATE(text, ctx)[0] if text.startswith(OPEN) else text


def env_text(value):
    """An expression's value as the runner writes it into the environment."""
    if value is None:
        return ""
    return str(value).lower() if isinstance(value, bool) else str(value)


def flow(text):
    """A flow list, which the text loader leaves as text: [a, 'b']."""
    return [t.strip().strip("'\"") for t in text.strip().strip("[]").split(",") if t.strip()]


def step(job, **want):
    found = [s for s in load(CI)["jobs"][job]["steps"] if all(s.get(k) == v for k, v in want.items())]
    if len(found) != 1:
        raise AssertionError("%s has %d steps with %r" % (job, len(found), want))
    return found[0]


def bash(script, cwd, env):
    return subprocess.run(["bash", "--noprofile", "--norc", "-eo", "pipefail", "-c", script], cwd=cwd, env=env,
                          capture_output=True, text=True, timeout=60)


def context(event="push", ref=MAIN, head="o/r", server=GITHUB, **variables):
    payload = {}
    if event == "pull_request":
        payload = {"pull_request": {"draft": False, "labels": [], "head": {"repo": {"full_name": head}}}}
    return {"github": {"event_name": event, "ref": ref, "server_url": server, "repository": "o/r",
                       "event": payload},
            "vars": variables, "needs": {}, "steps": {}, "env": {}, "runner": {"environment": "github-hosted"}}


# --- The scope step ---------------------------------------------------------

BASE_FILES = {"src/a.c": "int a;\n", "docs/a.md": "a\n", "README.md": "r\n"}


class Push:
    """A push to main: the runner's clone holds one commit, the pushed one,
    and origin holds the one before it."""

    def __init__(self, change):
        self.change = change

    def __enter__(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name
        # No GIT_* setting and no configuration of the caller.
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
        self.env.update(HOME=self.dir, GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1",
                        GIT_AUTHOR_NAME="t", GIT_AUTHOR_EMAIL="t@example.com",
                        GIT_COMMITTER_NAME="t", GIT_COMMITTER_EMAIL="t@example.com")
        origin = os.path.join(self.dir, "origin")
        self.git(self.dir, "init", "-q", "-b", "main", origin)
        self.before = self.commit(origin, BASE_FILES)
        self.sha = self.commit(origin, self.change)
        self.git(self.dir, "clone", "-q", "--depth=1", "file://" + origin, "work")
        return self

    def __exit__(self, *_):
        self.tmp.cleanup()

    def git(self, cwd, *args):
        return subprocess.run(["git", *args], cwd=cwd, env=self.env, check=True, capture_output=True,
                              text=True, timeout=60).stdout.strip()

    def commit(self, repo, files):
        for name, text in files.items():
            path = os.path.join(repo, name)
            if text is None:
                os.remove(path)
                continue
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w", encoding="utf-8") as f:
                f.write(text)
        self.git(repo, "add", "-A")
        self.git(repo, "commit", "-q", "--allow-empty", "-m", "c")
        return self.git(repo, "rev-parse", "HEAD")

    def scope(self, event="push", ref=MAIN, before=None):
        """The outputs of ci.yml's scope step for this push."""
        work = os.path.join(self.dir, "work")
        out = os.path.join(self.dir, "out")
        open(out, "w", encoding="utf-8").close()
        workflow_env = {k: v for k, v in load(CI)["env"].items() if v and OPEN not in v}
        env = dict(self.env, **workflow_env)
        env.update(CI_FULL_LABEL="false", BASE=self.before, HEAD=self.sha, EVENT=event, MERGE_QUEUE="true",
                   REF=ref, BEFORE=self.before if before is None else before, PUSH_SHA=self.sha,
                   READ_TOKEN="fake", GITHUB_SERVER_URL=GITHUB, GITHUB_OUTPUT=out)
        for name in ("CI_COMPONENTS", "CI_AFFECTED_ALL_PATTERN"):
            env.setdefault(name, "")
        r = bash(step("preflight", id="diff")["run"], work, env)
        if r.returncode:
            raise AssertionError(r.stdout + r.stderr)
        with open(out, encoding="utf-8") as f:
            return dict(line.split("=", 1) for line in f.read().splitlines()), r.stdout


def scope_of(change, **kw):
    with Push(change) as push:
        return push.scope(**kw)


DOCS_CHANGE = {"README.md": "new\n", "docs/img/b.svg": "<svg/>\n", "sdk/go/README.md": "s\n"}
MIXED_CHANGE = {"docs/a.md": "new\n", "src/a.c": "int b;\n"}
UNREAD = "::notice title=docs-only push::the diff from the previous main commit is empty or unreadable"


class ScopeStep(unittest.TestCase):
    def assert_everything_runs(self, out):
        self.assertEqual({k: out[k] for k in ("docs_push", "docs_only", "lint_gates", "integration_paths",
                                              "code_paths", "go_paths", "components")},
                         {"docs_push": "false", "docs_only": "false", "lint_gates": "true",
                          "integration_paths": "true", "code_paths": "true", "go_paths": "true",
                          "components": ",all,"})

    def test_docs_only_push(self):
        out, said = scope_of(DOCS_CHANGE)
        self.assertEqual((out["docs_push"], out["docs_only"], out["lint_gates"], out["integration_paths"]),
                         ("true", "true", "false", "false"), said)

    def test_push_that_also_changes_code(self):
        for change in (MIXED_CHANGE, {"src/a.c": "int b;\n"},
                       # Code removed beside a docs change, and code moved into docs/.
                       {"src/a.c": None, "README.md": "new\n"},
                       {"src/a.c": None, "docs/a.c": BASE_FILES["src/a.c"]}):
            with self.subTest(change=change):
                out, said = scope_of(change)
                self.assert_everything_runs(out)
                self.assertNotIn(UNREAD, said)

    def test_unreadable_or_empty_comparison(self):
        with Push(DOCS_CHANGE) as push:
            # A commit origin does not have: the fetch fails.
            out, said = push.scope(before="f" * 40)
            self.assert_everything_runs(out)
            self.assertIn(UNREAD, said)
            # No previous commit, or not a commit id: nothing is fetched.
            for before in ("0" * 40, "", "main"):
                with self.subTest(before=before):
                    out, said = push.scope(before=before)
                    self.assert_everything_runs(out)
        out, said = scope_of({})
        self.assert_everything_runs(out)
        self.assertIn(UNREAD, said)

    def test_only_a_push_to_main_is_a_docs_push(self):
        with Push(DOCS_CHANGE) as push:
            for event, ref in (("push", "refs/heads/feature"), ("merge_group", QUEUE_REF),
                               ("schedule", MAIN), ("workflow_dispatch", MAIN)):
                with self.subTest(event=event, ref=ref):
                    self.assert_everything_runs(push.scope(event=event, ref=ref)[0])
            # A docs-only pull request keeps its own scope.
            push.git(os.path.join(push.dir, "work"), "fetch", "-q", "--unshallow")
            out, said = push.scope(event="pull_request", ref="refs/pull/1/merge")
            self.assertEqual((out["docs_push"], out["docs_only"], out["lint_gates"]), ("false", "true", "true"), said)


# --- The jobs and CI Gate ---------------------------------------------------

class Run:
    """The jobs of one ci.yml run on github.com, hosted, with no toolchain
    image in the registry, and what CI Gate says of them. scope is the scope
    step's outputs; forced gives a job another result than its own."""

    def __init__(self, scope, event="push", ref=MAIN, forced=None):
        self.jobs = load(CI)["jobs"]
        self.ctx = context(event, ref, CI_MERGE_QUEUE="true", CI_RUNNER_POOL="hosted")
        self.ctx["env"]["CI_FULL_TIER"] = EVALUATE(load(CI)["env"]["CI_FULL_TIER"], self.ctx)[0]
        steps = {"diff": scope, "guard": {"verdict": "run"}, "toolchain": {"hit": "false"},
                 "runner": {"runner": '"ubuntu-latest"', "runner_docker": '"ubuntu-latest"'}}
        ctx = dict(self.ctx, steps={k: {"outputs": v} for k, v in steps.items()})
        # No esp32 image in the registry either, on a run whose step asks.
        asks = [s for s in self.jobs["preflight"]["steps"] if s.get("id") == "esp32_image"][0]["if"]
        if TRUTHY(evaluate(asks, ctx)):
            ctx["steps"]["esp32_image"] = {"outputs": {"hit": "false"}}
        self.outputs = {"preflight": {k: env_text(evaluate(v, ctx))
                                      for k, v in self.jobs["preflight"]["outputs"].items()},
                        "toolchain": {"artifact": "toolchain"}, "integration-image": {"artifact": "it"},
                        "esp32-image": {"artifact": "esp32", "id": "sha256:e"}}
        self.forced = forced or {}
        self.results = {}
        for name in self.jobs:
            self.result(name)

    def needs(self, name):
        needs = [n for n in flow(str(self.jobs[name].get("needs") or ""))]
        return {n: {"result": self.result(n),
                    "outputs": self.outputs.get(n, {}) if self.result(n) == "success" else {}} for n in needs}

    def result(self, name):
        if name not in self.results:
            needs = self.needs(name)
            cond = str(self.jobs[name].get("if", ""))
            # Without a status function a job needs every job before it.
            status = re.search(r"\b(always|cancelled|failure)\(\)", cond)
            ok = bool(status) or all(n["result"] == "success" for n in needs.values())
            ok = ok and (not cond or TRUTHY(evaluate(cond, dict(self.ctx, needs=needs))))
            self.results[name] = self.forced.get(name, "success" if ok else "skipped")
        return self.results[name]

    def ran(self):
        return {name for name, result in self.results.items() if result == "success"}

    def gate(self):
        script = re.sub(r"\$\{\{ needs\.([a-z0-9-]+)\.result \}\}", lambda m: self.results[m.group(1)],
                        verdict.gate_script())
        ctx = dict(self.ctx, needs=self.needs("ci-gate"))
        # A failed job's outputs are still read; only the results differ here.
        ctx["needs"]["preflight"]["outputs"] = self.outputs["preflight"]
        env = {k: env_text(evaluate(v, ctx)) for k, v in verdict.gate_env().items()}
        with tempfile.TemporaryDirectory() as d:
            return bash(script, d, dict(os.environ, **env))


class DocsOnlyPush(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.docs = scope_of(DOCS_CHANGE)[0]
        cls.mixed = scope_of(MIXED_CHANGE)[0]
        cls.unread = scope_of(DOCS_CHANGE, before="f" * 40)[0]

    def test_docs_push_runs_the_docs_checks_only_and_passes(self):
        run = Run(self.docs)
        self.assertEqual(run.ran(), DOCS_PUSH_JOBS)
        r = run.gate()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        for name in ("toolchain", "unit", "lint", "cortex-m", "tfm-secure", "esp32-image", "esp32-build", "esp32-qemu-test",
                     "optee-stack", "optee", "integration-image", "integration", "template-harness"):
            self.assertIn("SKIP %s (docs-only push to main: only the docs checks run)" % name, r.stdout)

    def test_docs_push_still_needs_every_docs_check(self):
        for name in sorted(DOCS_PUSH_JOBS - {"ci-gate"}):
            for result in ("skipped", "failure", "cancelled"):
                with self.subTest(job=name, result=result):
                    r = Run(self.docs, forced={name: result}).gate()
                    self.assertNotEqual(r.returncode, 0, r.stdout)
                    self.assertIn("FAIL %s (%s)" % (name, result), r.stdout)

    def test_docs_push_hides_no_failure(self):
        for name in sorted(PUSH_JOBS - DOCS_PUSH_JOBS - {"publish-integration-image"}):
            with self.subTest(job=name):
                r = Run(self.docs, forced={name: "failure"}).gate()
                self.assertNotEqual(r.returncode, 0, r.stdout)
                self.assertIn("FAIL %s (failure)" % name, r.stdout)

    def test_every_other_push_runs_every_job(self):
        for what, scope in (("mixed", self.mixed), ("unreadable", self.unread)):
            with self.subTest(push=what):
                run = Run(scope)
                self.assertEqual(run.ran(), PUSH_JOBS)
                r = run.gate()
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertNotIn("docs-only push", r.stdout)

    def test_every_other_push_fails_on_a_skipped_job(self):
        # publish-integration-image is after the gate's jobs and not in it.
        for name in sorted(PUSH_JOBS - {"ci-gate", "publish-integration-image"}):
            with self.subTest(job=name):
                r = Run(self.mixed, forced={name: "skipped"}).gate()
                self.assertNotEqual(r.returncode, 0, r.stdout)
                self.assertIn("FAIL %s (skipped)" % name, r.stdout)

    def test_docs_only_pull_request_is_as_before(self):
        scope = dict(self.docs, docs_push="false", lint_gates="true")
        run = Run(scope, event="pull_request", ref="refs/pull/1/merge")
        self.assertEqual(run.ran(), {"preflight", "toolchain", "image", "lint-gates", "signatures", "row",
                                     "gitleaks", "ci-gate"})
        r = run.gate()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertNotIn("docs-only push", r.stdout)

    def test_image_job_builds_no_image_on_a_docs_push(self):
        builds = {"Pull the toolchain image from the registry cache", "Build the toolchain image"}
        for scope, want in ((self.docs, set()), (self.mixed, builds)):
            run = Run(scope)
            ctx = dict(run.ctx, needs=run.needs("image"))
            on = {s.get("name") for s in run.jobs["image"]["steps"]
                  if "if" not in s or TRUTHY(evaluate(OPEN + " " + s["if"] + " }}" if OPEN not in s["if"]
                                                      else s["if"], ctx))}
            with self.subTest(docs_push=scope["docs_push"]):
                self.assertEqual(on & builds, want)
                self.assertLessEqual({"Tear down", "Releasability (private patterns)"}, on)


class CompanionPaths(unittest.TestCase):
    PATHS = ("README.md", "docs/a.md", "docs/a.c", "docs/x/y/z.png", "docs/.hidden", "sdk/go/README.md",
             ".github/workflows/CHANGELOG-ci.md", ".md", "a.b.md", "src/docs/a.c", "docs", "docsx/a.c", "docs.c",
             "README.mdx", "README.MD", "a.md/b.c", "xmd", "Makefile", "src/core/a.c", ".github/workflows/ci.yml",
             "sdk/docs/a.go", "Docs/a.c")

    @staticmethod
    def glob_regex(pattern):
        """GitHub's path filter: ** takes any character, * any but a slash."""
        parts = re.split(r"(\*\*|\*)", pattern)
        return "".join({"**": ".*", "*": "[^/]*"}.get(p, re.escape(p)) for p in parts)

    def grep(self, pattern):
        """The paths the scope step's own grep -E takes as documentation."""
        r = subprocess.run(["grep", "-E", pattern], input="\n".join(self.PATHS) + "\n", capture_output=True,
                           text=True, timeout=60)
        return set(r.stdout.splitlines())

    def test_paths_ignore_is_the_docs_only_pattern(self):
        docs = self.grep(load(CI)["env"]["DOCS_ONLY_PATTERN"])
        self.assertTrue(docs and docs != set(self.PATHS))
        for name in COMPANIONS:
            with self.subTest(workflow=name):
                on = load(os.path.join(WORKFLOWS, name))["on"]
                self.assertEqual(flow(on["push"]["branches"]), ["main"])
                ignored = ast.literal_eval(on["push"]["paths-ignore"])
                self.assertEqual({p for p in self.PATHS
                                  if any(re.fullmatch(self.glob_regex(g), p) for g in ignored)}, docs)

    def test_no_other_trigger_is_filtered(self):
        for name in COMPANIONS + ("ci.yml",):
            for event, conf in load(os.path.join(WORKFLOWS, name))["on"].items():
                if not isinstance(conf, dict) or (event == "push" and name != "ci.yml"):
                    continue
                with self.subTest(workflow=name, event=event):
                    self.assertFalse({"paths", "paths-ignore"} & set(conf))


# --- The artifact downloads -------------------------------------------------

RETRIED = ", retried once (v1.86.3)"
RECORD = "Record the download path (v1.86.3)"
# These have no fallback: a download that fails twice fails the job, in the
# step after it, which names the image and the job that builds it.
ESP32_JOBS = ("esp32-build", "esp32-qemu-test")


class Downloads(unittest.TestCase):
    """v1.86.2 and v1.86.3."""

    def pairs(self):
        """(job, first, retry, the step after) of every download."""
        for name, job in load(CI)["jobs"].items():
            steps = job.get("steps", [])
            at = [i for i, s in enumerate(steps) if str(s.get("uses")).startswith("actions/download-artifact@")]
            self.assertEqual(len(at) % 2, 0, "%s: a download without its retry" % name)
            for first, retry in zip(at[::2], at[1::2]):
                self.assertEqual(retry, first + 1, name)
                yield name, steps[first], steps[retry], steps[retry + 1]

    def test_every_download_has_a_limit_and_one_retry(self):
        jobs = []
        for name, first, retry, _ in self.pairs():
            jobs.append(name)
            with self.subTest(job=name, step=first["name"]):
                for s in (first, retry):
                    self.assertEqual(s.get("timeout-minutes"), "10")
                self.assertEqual(first.get("continue-on-error"), "true")
                self.assertEqual((retry["name"], retry["id"]), (first["name"] + RETRIED, first["id"] + "_retry"))
                self.assertEqual((retry["uses"], retry["with"]), (first["uses"], first["with"]))
        self.assertEqual(sorted(jobs), sorted(["image", "unit", "lint", "cortex-m", "tfm-secure", "optee",
                                               "lint-gates", "integration", "soak", "esp32-build", "esp32-qemu-test"]
                                              + ["publish-integration-image"] * 2))

    def test_retry_runs_only_after_a_failed_download(self):
        for name, first, retry, _ in self.pairs():
            for artifact, outcome, want in (("a", "failure", True), ("a", "success", False),
                                            ("", "skipped", False)):
                ctx = context()
                ctx["needs"] = {n: {"outputs": {"artifact": artifact}}
                                for n in ("toolchain", "integration-image", "esp32-image")}
                ctx["steps"] = {first["id"]: {"outcome": outcome}, "probe": {"outputs": {"has_target": "true"}}}
                with self.subTest(job=name, step=first["name"], artifact=artifact, outcome=outcome):
                    if "if" in first:
                        self.assertEqual(TRUTHY(evaluate(first["if"], ctx)), artifact != "")
                    elif not artifact:
                        continue    # the download is unconditional: it is never skipped
                    self.assertEqual(TRUTHY(evaluate(retry["if"], ctx)), want)

    def test_only_a_download_with_a_fallback_may_fail_twice(self):
        for name, first, retry, after in self.pairs():
            with self.subTest(job=name, step=first["name"]):
                if name == "optee":
                    self.assertIsNone(retry.get("continue-on-error"))
                    continue
                self.assertEqual(retry.get("continue-on-error"), "true")
                if name in ESP32_JOBS:
                    self.assertEqual(after["name"], "Reuse the esp32 image")
                    self.assertIsNone(after.get("continue-on-error"))
                    ctx = context()
                    ctx["steps"] = {s["id"]: {"outcome": "failure"} for s in (first, retry)}
                    self.assertEqual(evaluate(after["env"]["IMAGE_BUILD"], ctx), "never")
                    self.assertEqual(env_text(evaluate(after["env"]["IMAGE_TAR"], ctx)), "")
                    continue
                self.assertEqual(after["name"], RECORD)
                self.assertEqual(after.get("if"), first.get("if"))
                self.assertEqual(after["env"], {"WHAT": first["name"],
                                                "FIRST": OPEN + " steps.%s.outcome }}" % first["id"],
                                                "RETRY": OPEN + " steps.%s.outcome }}" % retry["id"]})

    def test_the_run_says_which_path_was_taken(self):
        scripts = {after["run"] for name, _, _, after in self.pairs() if name not in ("optee",) + ESP32_JOBS}
        self.assertEqual(len(scripts), 1)
        script = scripts.pop()
        for first, retry, says, warns in (
                ("success", "skipped", "the artifact, on the first try", False),
                ("failure", "success", "the artifact, on the retry", False),
                ("failure", "failure", "the registry pull: both downloads failed (failure, failure)", True)):
            with self.subTest(first=first, retry=retry), tempfile.TemporaryDirectory() as d:
                summary = os.path.join(d, "summary")
                r = bash(script, d, dict(os.environ, WHAT="Download it", FIRST=first, RETRY=retry,
                                         GITHUB_STEP_SUMMARY=summary))
                self.assertEqual(r.returncode, 0, r.stderr)
                with open(summary, encoding="utf-8") as f:
                    self.assertEqual(f.read(), "- Download it: %s\n" % says)
                self.assertEqual("::warning title=download::" in r.stdout, warns, r.stdout)


# --- The runners ------------------------------------------------------------

# Every job's runs-on before v1.90.0, which these must stay equal to. They
# are written out here so that a change of the file cannot move both sides.
ON_POOL = "github.server_url == 'https://github.com' && fromJSON(needs.preflight.outputs.runner_docker) || 'bigdisk'"
ON_GATE = ("github.server_url == 'https://github.com' && "
           "fromJSON(needs.preflight.outputs.runner || '\"ubuntu-latest\"') || 'ci-gate'")
ON_BATCH = "github.server_url == 'https://github.com' && 'ubuntu-latest' || 'batch'"
ON_PREFLIGHT = (
    "vars.CI_RUNNER_POOL == 'balanced' && (github.server_url == 'https://github.com' && github.event_name == 'push' "
    "&& github.ref == 'refs/heads/main' && vars.CI_MAIN_RUNNER_LABEL && vars.CI_MAIN_RUNNER_LABEL_DOCKER && "
    "'ubuntu-latest' || github.server_url == 'https://github.com' && ((github.event_name == 'push' && github.ref == "
    "'refs/heads/main') || (github.event_name == 'pull_request' && github.event.pull_request.head.repo.full_name == "
    "github.repository) || github.event_name == 'merge_group') && fromJSON(vars.CI_PREFLIGHT_RUNS_ON || "
    "'[\"self-hosted\",\"linux\",\"x64\",\"bigdisk\"]') || 'ubuntu-latest') || 'ubuntu-latest'")
LIGHT_BEFORE = {"preflight": ON_PREFLIGHT, "row": ON_GATE, "template-harness": ON_BATCH, "gitleaks": ON_BATCH,
                "ci-gate": ON_GATE, "queue-sweep": "'ubuntu-latest'"}
HOSTED_JOBS = {"toolchain", "publish-integration-image", "signatures"}
POOL_JOBS = {"image", "unit", "lint", "cortex-m", "tfm-secure", "esp32-image", "esp32-build", "esp32-qemu-test", "optee-stack",
             "optee", "lint-gates", "integration-image", "integration", "soak"}
# (event, ref, head repository, a run of this repository's own code)
EVENTS = (("push", MAIN, "", True), ("push", "refs/heads/feature", "", False), ("merge_group", QUEUE_REF, "", True),
          ("pull_request", "refs/pull/1/merge", "o/r", True), ("pull_request", "refs/pull/1/merge", "fork/r", False),
          ("schedule", MAIN, "", False), ("workflow_dispatch", MAIN, "", False))


class LightRunner(unittest.TestCase):
    """v1.90.0: CI_LIGHT_RUNNER."""

    def cases(self):
        """(event, ref, head, own, server, pool) of every kind of run."""
        for case in EVENTS:
            for server in (GITHUB, "https://forge.example"):
                for pool in ("balanced", "hosted", "self-hosted", None):
                    yield case + (server, pool)

    def runs_on(self, text, case, **variables):
        event, ref, head, _, server, pool = case
        if pool is not None:
            variables["CI_RUNNER_POOL"] = pool
        ctx = context(event, ref, head, server, **variables)
        ctx["needs"] = {"preflight": {"outputs": {"runner": '["self-hosted","linux","x64","bigdisk"]'}}}
        return evaluate(text, ctx)

    def test_unset_gives_the_runner_of_before(self):
        jobs = load(CI)["jobs"]
        for case in self.cases():
            for variables in ({}, {"CI_LIGHT_RUNNER": ""}, {"CI_LIGHT_RUNNER": "other"},
                              {"CI_MAIN_RUNNER_LABEL": "m", "CI_MAIN_RUNNER_LABEL_DOCKER": "m-docker"},
                              {"CI_PREFLIGHT_RUNS_ON": '"ubuntu-24.04"'}):
                for name, before in LIGHT_BEFORE.items():
                    with self.subTest(job=name, case=case, variables=variables):
                        self.assertEqual(self.runs_on(jobs[name]["runs-on"], case, **variables),
                                         self.runs_on(OPEN + " " + before + " }}", case, **variables))

    def test_set_moves_the_light_jobs_of_own_runs_under_balanced(self):
        jobs = load(CI)["jobs"]
        for case in self.cases():
            light = case[3] and case[4] == GITHUB and case[5] == "balanced"
            for label in ("light", "bigdisk", "bigdisk-docker"):
                for name, before in LIGHT_BEFORE.items():
                    with self.subTest(job=name, case=case, label=label):
                        want = (["self-hosted", "linux", "x64", label, "pr-tier"] if light
                                else self.runs_on(OPEN + " " + before + " }}", case))
                        self.assertEqual(self.runs_on(jobs[name]["runs-on"], case, CI_LIGHT_RUNNER=label), want)

    def test_every_other_job_is_as_before(self):
        want = dict.fromkeys(HOSTED_JOBS, "ubuntu-latest")
        want.update(dict.fromkeys(POOL_JOBS, OPEN + " " + ON_POOL + " }}"))
        self.assertEqual({name: job["runs-on"] for name, job in load(CI)["jobs"].items()
                          if name not in LIGHT_BEFORE and "runs-on" in job}, want)

    def test_policy_takes_the_exact_text_in_ci_yml_only(self):
        text = load(CI)["jobs"]["gitleaks"]["runs-on"]
        r = runner.run_policy(runner.job(text), name="ci.yml")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        r = runner.run_policy(runner.job(text))
        self.assertNotEqual(r.returncode, 0, r.stdout)
        for old, new in (("vars.CI_RUNNER_POOL == 'balanced' && ", ""), ('"bigdisk-docker"]', '"bigdisk-docker","x"]'),
                         (" == github.repository)", " != '')")):
            with self.subTest(removed=old):
                self.assertIn(old, text)
                r = runner.run_policy(runner.job(text.replace(old, new, 1)), name="ci.yml")
                self.assertNotEqual(r.returncode, 0, r.stdout)
                self.assertIn("CI_LIGHT_RUNNER", r.stdout + r.stderr)

    def test_no_file_gives_the_variables_a_value(self):
        files = glob.glob(os.path.join(os.path.dirname(WORKFLOWS), "**", "*"), recursive=True)
        files = [p for p in files if p.endswith((".yml", ".yaml", ".json"))]
        self.assertIn(CI, files)
        value = re.compile(r"(CI_LIGHT_RUNNER|CI_PR_RUNNER_LABEL)(\"|')?\s*(:|=(?!=)|\|\|)")
        for path in files:
            with open(path, encoding="utf-8") as f:
                for n, line in enumerate(f, 1):
                    # The two messages that show a refused label name it so.
                    if "::warning::" not in line and not line.lstrip().startswith("#"):
                        self.assertIsNone(value.search(line), "%s:%d" % (os.path.basename(path), n))


class PullRequestLabel(unittest.TestCase):
    """v1.88.0: CI_PR_RUNNER_LABEL, on the pools and on nothing else."""

    balance = runner.BalancedPool.balance
    PULL = dict(event="pull_request", head="o/r", ref="refs/pull/1/merge")
    LABELLED = ('runner=["self-hosted","linux","x64","bigdisk","pr-tier"]\n'
                'runner_docker=["self-hosted","linux","x64","bigdisk-docker","pr-tier"]\n')

    def outputs(self, label, routes=None, more=None, **kw):
        """The step's outputs, its PL read from the workflow's expression."""
        variables = {} if label is None else {"CI_PR_RUNNER_LABEL": label}
        env = step("preflight", name="Balanced runner pool (ruling 1137)")["env"]
        extra = dict(more or {}, PL=env_text(evaluate(env["PL"], context(**variables))))
        out, outputs, _ = self.balance(runner.pool() if routes is None else routes, extra_env=extra, **kw)
        return outputs, out

    def test_unset_gives_the_labels_of_before(self):
        for label in (None, ""):
            for kw in ({}, self.PULL):
                with self.subTest(label=label, **kw):
                    outputs, out = self.outputs(label, **kw)
                    self.assertEqual(outputs, runner.SELF_OUT, out)
                    self.assertNotIn("CI_PR_RUNNER_LABEL", out)

    def test_set_adds_it_to_a_pull_request_and_a_push(self):
        for kw in ({}, self.PULL):
            with self.subTest(**kw):
                self.assertEqual(self.outputs("pr-tier", **kw)[0], self.LABELLED)

    def test_set_changes_no_other_run(self):
        queue = dict(event="merge_group", ref=runner.BalancedPool.QREF)
        self.assertEqual(self.outputs("pr-tier", **queue)[0], runner.SELF_OUT)
        fork = dict(self.PULL, head="fork/r")
        self.assertEqual(self.outputs("pr-tier", **fork)[0], runner.HOSTED_OUT)
        main_only = {"ML": "tfw-main", "MLD": "tfw-main-docker"}
        self.assertEqual(self.outputs("pr-tier", more=main_only)[0], runner.MAIN_OUT)

    def test_a_value_that_is_no_label_is_refused(self):
        outputs, out = self.outputs('x","y', **self.PULL)
        self.assertEqual(outputs, runner.SELF_OUT, out)
        self.assertIn("::warning::runner selection: CI_PR_RUNNER_LABEL=", out)


class FixedRunSizeIsGone(unittest.TestCase):
    def test_no_run_d_in_any_workflow(self):
        for path in glob.glob(os.path.join(WORKFLOWS, "*.yml")):
            with open(path, encoding="utf-8") as f:
                self.assertIsNone(re.search(r"\bRUN_D\b", f.read()), os.path.basename(path))


class JobLimits(unittest.TestCase):
    def test_light_jobs_have_25_minutes(self):
        jobs = load(CI)["jobs"]
        self.assertEqual({n: jobs[n]["timeout-minutes"] for n in ("preflight", "row", "gitleaks")},
                         dict.fromkeys(("preflight", "row", "gitleaks"), "25"))


if __name__ == "__main__":
    unittest.main()
