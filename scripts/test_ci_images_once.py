# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""One CI run builds the esp32 image at most once.

The image is 10 GB and takes 8 to 22 minutes to build. preflight looks for
main's published build of the same inputs; the esp32-image job builds it when
there is none; every other job takes one of the two, or fails and says which
job was to build it. These tests read the workflow files and hold:

  Build    which jobs can build the image, in every workflow
  Handover what a job that uses the image is given, and what it does without
  Gate     CI Gate's verdict on the builder
  Publish  who writes main's tag, and when
  Cache    scripts/ci-image-cache.sh for the esp32 family, on a stub docker

Standard library only. Run: python3 scripts/test_ci_images_once.py
"""

import glob
import os
import re
import stat
import subprocess
import tempfile
import unittest
from unittest import mock

import test_ci_v190 as v190
import test_ci_verdict as verdict
from test_ci_workflow_text import load

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
WORKFLOWS = os.path.join(REPO, ".github", "workflows")
BUILDER = "esp32-image"
# (workflow, job): the jobs that run something in the esp32 image.
USERS = {("ci.yml", "esp32-build"), ("ci.yml", "esp32-qemu-test"),
         ("esp32-qemu-dispatch.yml", "esp32-qemu-dispatch")}
IMAGE_ID = "sha256:" + "a" * 64
OTHER_ID = "sha256:" + "b" * 64
DIGEST = "sha256:" + "c" * 64
REF = "ghcr.io/o/r/esp32@" + DIGEST


def workflows():
    return {os.path.basename(p): load(p) for p in sorted(glob.glob(os.path.join(WORKFLOWS, "*.yml")))}


def jobs_of(name):
    return load(os.path.join(WORKFLOWS, name))["jobs"]


def scripts_of(job):
    """(step, its script without comment lines) of every step that runs one."""
    for step in job.get("steps") or []:
        if "run" in step:
            yield step, "".join(l for l in str(step["run"]).splitlines(True) if not l.lstrip().startswith("#"))


def takes(script):
    return bool(re.search(r"\bdocker-image-esp32\b", script))


def may_build(step, script):
    """Whether the step can build the esp32 image on github.com. The two
    whole-set targets of mk/docker.mk build or take it with the others."""
    if re.search(r"\bdocker-build-esp32\b|\bdocker-(build|images)(?![-\w])", script):
        return True
    if re.search(r"ci-image-cache\.sh publish \"\$FAMILY\"", script):
        return True
    switch = (step.get("env") or {}).get("IMAGE_BUILD", "")
    return takes(script) and v190.evaluate(switch, v190.context()) != "never"


def written_exec(path, body):
    with open(path, "w", encoding="utf-8") as f:
        f.write(body)
    os.chmod(path, os.stat(path).st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)


class Build(unittest.TestCase):
    def test_one_job_of_each_workflow_may_build_the_image(self):
        found = {(name, jid) for name, wf in workflows().items() for jid, job in (wf.get("jobs") or {}).items()
                 if any(may_build(step, script) for step, script in scripts_of(job))}
        # scans.yml is the nightly scan: a run of its own with one job.
        self.assertEqual(found, {("ci.yml", BUILDER), ("esp32-qemu-dispatch.yml", BUILDER),
                                 ("toolchain-image.yml", "publish-families"), ("scans.yml", "scans")})

    def test_the_builder_runs_only_when_main_published_none(self):
        job = jobs_of("ci.yml").get(BUILDER)
        self.assertIsNotNone(job, "ci.yml has no job " + BUILDER)
        for hit, want in (("false", True), ("true", False), ("", False)):
            with self.subTest(hit=hit):
                ctx = v190.context()
                ctx["needs"] = {"preflight": {"result": "success", "outputs": {
                    "verdict": "run", "docs_only": "false", "esp32_hit": hit}}}
                self.assertEqual(v190.TRUTHY(v190.evaluate(job["if"], ctx)), want)

    def test_the_registry_is_asked_only_on_a_run_with_esp32_work(self):
        asks = [s for s in jobs_of("ci.yml")["preflight"]["steps"] if s.get("id") == "esp32_image"]
        self.assertEqual(len(asks), 1, "preflight has no step that resolves the esp32 image")
        for event, changed, docs, want in (
                ("push", "false", "false", True), ("push", "false", "true", False),
                ("schedule", "false", "false", True), ("workflow_dispatch", "false", "false", True),
                ("pull_request", "true", "false", True), ("pull_request", "false", "false", False),
                ("merge_group", "true", "false", True), ("merge_group", "false", "false", False)):
            with self.subTest(event=event, changed=changed, docs=docs):
                ctx = v190.context(event)
                ctx["steps"] = {"guard": {"outputs": {"verdict": "run"}}, "diff": {"outputs": {"docs_only": docs}},
                                "esp32": {"outputs": {"esp32": changed}}}
                self.assertEqual(v190.TRUTHY(v190.evaluate(asks[0]["if"], ctx)), want)

    def test_the_test_matrix_is_whole(self):
        legs = [(leg["target"], leg["part"])
                for leg in jobs_of("ci.yml")["esp32-qemu-test"]["strategy"]["matrix"]["include"]]
        self.assertEqual(legs, [("esp32c3", part) for part in ("ota", "ota-rounds", "ota-confirm", "gate", "prov")]
                         + [("esp32", part) for part in ("ota", "ota-rounds", "ota-confirm", "gate")])


class Handover(unittest.TestCase):
    def users(self):
        for name, jid in sorted(USERS):
            job = jobs_of(name)[jid]
            take = [i for i, s in enumerate(job["steps"]) if takes(str(s.get("run", "")))]
            self.assertEqual(len(take), 1, "%s takes the image in %d steps" % (jid, len(take)))
            yield jid, job, take[0]

    def context(self, artifact="", image_id="", ref="", held="", first="skipped", retry="skipped"):
        ctx = v190.context()
        ctx["runner"]["temp"] = "/t"
        ctx["needs"] = {BUILDER: {"result": "success" if artifact else "skipped",
                                  "outputs": {"artifact": artifact, "id": image_id}},
                        "preflight": {"result": "success", "outputs": {"esp32_ref": ref}}}
        ctx["steps"] = {"esp32_held": {"outputs": {"held": held}}, "dl_esp32": {"outcome": first},
                        "dl_esp32_retry": {"outcome": retry}}
        return ctx

    def test_every_job_that_names_the_image_is_known_and_takes_it_first(self):
        found = set()
        for name, wf in workflows().items():
            for jid, job in (wf.get("jobs") or {}).items():
                scripts = [script for _, script in scripts_of(job)]
                if any(takes(script) or 'in-toolchain-image.sh "$ESP32_IMAGE"' in script for script in scripts):
                    found.add((name, jid))
        self.assertEqual(found, USERS)
        for jid, job, take in self.users():
            for i, step in enumerate(job["steps"][:take]):
                self.assertNotIn("$ESP32_IMAGE", str(step.get("run", "")), "%s step %d" % (jid, i))

    def test_they_never_build_and_need_the_builder(self):
        for jid, job, take in self.users():
            with self.subTest(job=jid):
                self.assertTrue({"preflight", BUILDER} <= set(v190.flow(str(job["needs"]))), job["needs"])
                env = job["steps"][take].get("env") or {}
                self.assertEqual(v190.evaluate(env.get("IMAGE_BUILD", ""), v190.context()), "never")
                # The forge runs no builder, so a job there may still build.
                forge = v190.context(server="https://forge.example")
                self.assertEqual(v190.evaluate(env["IMAGE_BUILD"], forge), "")

    def test_they_run_only_on_a_build_that_ended_well_or_was_not_needed(self):
        for jid, job, _ in self.users():
            for result, want in (("success", True), ("skipped", True), ("failure", False), ("cancelled", False)):
                with self.subTest(job=jid, result=result):
                    ctx = v190.context()
                    ctx["needs"] = {BUILDER: {"result": result, "outputs": {}}, "preflight": {
                        "result": "success", "outputs": {"verdict": "run", "docs_only": "false", "code_paths": "true",
                                                         "esp32": "true", "mq_skip": ""}}}
                    self.assertEqual(v190.TRUTHY(v190.evaluate(job["if"], ctx)), want)

    def test_they_are_given_what_the_run_has(self):
        tar = "/t/handoff-esp32/esp32.tar.gz"
        for jid, job, take in self.users():
            env = job["steps"][take].get("env") or {}
            for what, ctx, want in (
                    ("main's build", self.context(ref=REF), (REF, "", "")),
                    ("downloaded", self.context("a", IMAGE_ID, first="success"), ("", tar, IMAGE_ID)),
                    ("on the retry", self.context("a", IMAGE_ID, first="failure", retry="success"),
                     ("", tar, IMAGE_ID)),
                    ("on the daemon", self.context("a", IMAGE_ID, held="true"), ("", "", IMAGE_ID)),
                    ("did not arrive", self.context("a", IMAGE_ID, first="failure", retry="failure"),
                     ("", "", IMAGE_ID))):
                with self.subTest(job=jid, what=what):
                    got = tuple(v190.env_text(v190.evaluate(env.get(k, ""), ctx))
                                for k in ("IMAGE_REF", "IMAGE_TAR", "IMAGE_ID"))
                    self.assertEqual(got, want)

    def test_an_image_the_daemon_holds_is_not_downloaded(self):
        for jid, job, take in self.users():
            steps = {s.get("id"): s for s in job["steps"][:take]}
            self.assertIn("esp32_held", steps, "%s does not look for the image first" % jid)
            for held_id, want in ((IMAGE_ID, "true"), (OTHER_ID, "false")):
                with self.subTest(job=jid, held=want), tempfile.TemporaryDirectory() as d:
                    written_exec(os.path.join(d, "docker"),
                                 '#!/usr/bin/env bash\n[ "$1 $2 $3" = "image inspect %s" ]\n' % held_id)
                    out = os.path.join(d, "out")
                    r = v190.bash(steps["esp32_held"]["run"], d, dict(
                        os.environ, PATH=d + os.pathsep + os.environ["PATH"], IMAGE_ID=IMAGE_ID, GITHUB_OUTPUT=out))
                    self.assertEqual(r.returncode, 0, r.stderr)
                    with open(out, encoding="utf-8") as f:
                        self.assertEqual(f.read(), "held=%s\n" % want)
                    ctx = self.context("a", IMAGE_ID, held=want)
                    self.assertEqual(v190.TRUTHY(v190.evaluate(steps["dl_esp32"]["if"], ctx)), want == "false")

    def test_the_artifact_is_this_runs_own_under_the_name_the_builder_wrote(self):
        for name in ("ci.yml", "esp32-qemu-dispatch.yml"):
            with self.subTest(workflow=name):
                job = jobs_of(name).get(BUILDER)
                self.assertIsNotNone(job, "%s has no job %s" % (name, BUILDER))
                save = [script for step, script in scripts_of(job) if step.get("id") == "save"]
                self.assertEqual(len(save), 1)
                # A rerun uploads under a new name; it cannot overwrite the first.
                self.assertIn('echo "artifact=esp32-image-$GITHUB_RUN_ATTEMPT" >> "$GITHUB_OUTPUT"', save[0])
        for jid, job, _ in self.users():
            got = [s["with"] for s in job["steps"]
                   if str(s.get("uses")).startswith("actions/download-artifact@") and "esp32" in s["id"]]
            with self.subTest(job=jid):
                # No run-id, repository or token: only this run's artifacts.
                self.assertEqual(got, [{"name": v190.OPEN + " needs.esp32-image.outputs.artifact }}",
                                        "path": v190.OPEN + " runner.temp }}/handoff-esp32"}] * 2)

    def test_permissions_stay_least(self):
        for name in ("ci.yml", "esp32-qemu-dispatch.yml"):
            job = jobs_of(name).get(BUILDER)
            self.assertIsNotNone(job, "%s has no job %s" % (name, BUILDER))
            self.assertEqual(job["permissions"], {"contents": "read"})
        for jid, job, _ in self.users():
            self.assertEqual(job["permissions"].get("packages"), "read", jid)


class Gate(unittest.TestCase):
    def gate(self, event, skipped, hit, changed="false"):
        with mock.patch.dict(os.environ, ESP32_HIT=hit, SERVER_URL=v190.GITHUB):
            return verdict.run_gate_on(event, skipped, esp32=changed)

    def test_gate_needs_the_builder_and_reads_its_result(self):
        job = jobs_of("ci.yml")["ci-gate"]
        self.assertIn(BUILDER, v190.flow(str(job["needs"])))
        self.assertIn('check esp32-image "%s needs.esp32-image.result }}" ' % v190.OPEN, verdict.gate_script())
        self.assertEqual(verdict.gate_env()["ESP32_HIT"], v190.OPEN + " needs.preflight.outputs.esp32_hit }}")

    def test_a_skipped_builder_passes_only_when_no_build_was_needed(self):
        for event, hit, changed, line in (
                ("push", "true", "false", "SKIP esp32-image ("), ("push", "false", "false", "FAIL esp32-image (skipped)"),
                # preflight's step did not say: nothing shows that a build was not needed.
                ("push", "", "false", "FAIL esp32-image (skipped)"),
                ("workflow_dispatch", "", "false", "FAIL esp32-image (skipped)"),
                ("pull_request", "", "false", "SKIP esp32-image ("),
                ("pull_request", "false", "true", "FAIL esp32-image (skipped)"),
                ("merge_group", "", "false", "SKIP esp32-image ("),
                ("merge_group", "true", "true", "SKIP esp32-image (")):
            with self.subTest(event=event, hit=hit, changed=changed):
                r = self.gate(event, {BUILDER}, hit, changed)
                self.assertIn(line, r.stdout)
                if line.startswith("FAIL"):
                    self.assertNotEqual(r.returncode, 0, r.stdout)


class Publish(unittest.TestCase):
    def test_families_publish_when_the_toolchain_did_not_and_only_on_main(self):
        jobs = jobs_of("toolchain-image.yml")
        cond = jobs["publish-families"]["if"]
        self.assertEqual(jobs["publish-families"]["strategy"]["matrix"], {"family": "[esp32, optee]"})
        for event, ref, want in (("push", v190.MAIN, True), ("workflow_dispatch", v190.MAIN, True),
                                 ("push", "refs/heads/feature", False),
                                 ("workflow_dispatch", "refs/heads/feature", False),
                                 ("pull_request", "refs/pull/1/merge", False), ("schedule", v190.MAIN, False)):
            with self.subTest(event=event, ref=ref):
                self.assertEqual(v190.TRUTHY(v190.evaluate(cond, v190.context(event, ref))), want)
        # Without a status function a job is skipped when its need failed.
        self.assertRegex(cond, r"!cancelled\(\)")
        # The run still says so: the failure issue reads both jobs.
        self.assertEqual(v190.flow(str(jobs["failure-issue"]["needs"])), ["publish", "publish-families"])

    def test_no_other_job_writes_a_main_tag(self):
        # `-main` is written by ci-image-cache.sh publish alone, which needs
        # packages: write. ci.yml's one such job publishes the integration
        # image, and no other family.
        writers, publishers = set(), {}
        for name, wf in workflows().items():
            self.assertNotIn("packages", wf.get("permissions") or {}, name)
            for jid, job in (wf.get("jobs") or {}).items():
                if "write" in str((job.get("permissions") or {}).get("packages", "")):
                    writers.add((name, jid))
                for _, script in scripts_of(job):
                    self.assertNotRegex(script, r"\bdocker\s+(image\s+)?push\b", "%s %s" % (name, jid))
                    for family in re.findall(r"ci-image-cache\.sh publish(?: (\S+))?", script):
                        publishers[(name, jid)] = family
        self.assertEqual(publishers, {("ci.yml", "publish-integration-image"): "it",
                                      ("toolchain-image.yml", "publish"): 'MODULE_ENV_FILE="$RUNNER_TEMP/gomodauth.env"',
                                      ("toolchain-image.yml", "publish-families"): '"$FAMILY"'})
        self.assertEqual(writers, set(publishers))


# A docker whose images are lines `<name> <id>` of $STUB/images; an image file
# holds such lines too, so what `save` wrote `load` reads back.
STUB_DOCKER = r"""#!/usr/bin/env bash
id_of() { awk -v n="$1" '$1 == n || $2 == n { id = $2 } END { if (id == "") exit 1; print id }' "$STUB/images"; }
echo "docker $*" >> "$STUB/calls"
case "$1 $2" in
  "image inspect")
    id=$(id_of "${*: -1}") || exit 1
    case "$*" in *'{{.Id}}'*) echo "$id" ;; *) echo '{}' ;; esac ;;
  "image rm") ;;
  "history "*) echo 'RUN true' ;;
  "save -o") printf '%s %s\n' "$4" "$(id_of "$4")" > "$3" ;;
  "load -q") cat "$4" >> "$STUB/images" ;;
  "login ghcr.io") cat >/dev/null ;;
  "pull -q") echo "$3 $STUB_PULLS" >> "$STUB/images" ;;
  "tag "*) echo "$3 $(id_of "$2")" >> "$STUB/images" ;;
  *) echo "stub docker: $*" >&2; exit 99 ;;
esac
"""

# ghcr.io: a token for anyone, and a digest for the tag $STUB_PUBLISHED.
STUB_CURL = r"""#!/usr/bin/env bash
cat >/dev/null
case "${*: -1}" in
  https://ghcr.io/token*) echo '{"token":"t"}' ;;
  */manifests/"${STUB_PUBLISHED:-none}") printf 'Docker-Content-Digest: %s\r\n' "$STUB_DIGEST" ;;
  *) exit 22 ;;
esac
"""


class Cache(unittest.TestCase):
    """The handover's two ends, in the script the jobs run."""

    @classmethod
    def setUpClass(cls):
        def printed(target):
            env = {k: v for k, v in os.environ.items() if k not in ("IMAGE_CLASS", "MAKEFLAGS", "MAKELEVEL")}
            return subprocess.run(["make", "-s", target], cwd=REPO, env=env, capture_output=True, text=True,
                                  timeout=60, check=True).stdout.strip()
        cls.tag, cls.hash = printed("esp32-image"), printed("esp32-hash")

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name
        written_exec(os.path.join(self.dir, "docker"), STUB_DOCKER)
        written_exec(os.path.join(self.dir, "curl"), STUB_CURL)
        self.daemon()

    def daemon(self, *images):
        with open(os.path.join(self.dir, "images"), "w", encoding="utf-8") as f:
            f.writelines("%s %s\n" % image for image in images)

    def held(self):
        """The id the daemon has under the esp32 image's local tag."""
        with open(os.path.join(self.dir, "images"), encoding="utf-8") as f:
            return ([l.split()[1] for l in f if l.split()[0] == self.tag] or [""])[-1]

    def run_cache(self, *args, **env):
        clean = {k: v for k, v in os.environ.items()
                 if k not in ("IMAGE_CLASS", "IMAGE_REF", "IMAGE_TAR", "IMAGE_ID", "CI_CACHE_CLASS",
                              "MAKEFLAGS", "MAKELEVEL")}
        clean.update(PATH=self.dir + os.pathsep + os.environ["PATH"], STUB=self.dir, STUB_DIGEST=DIGEST,
                     STUB_PULLS=IMAGE_ID, GITHUB_SERVER_URL=v190.GITHUB, GITHUB_REPOSITORY="O/R",
                     GITHUB_EVENT_NAME="pull_request", GHCR_TOKEN="t")
        clean.update(env)
        return subprocess.run(["bash", "scripts/ci-image-cache.sh", *args], cwd=REPO, env=clean,
                              capture_output=True, text=True, timeout=60, stdin=subprocess.DEVNULL)

    def test_a_saved_image_is_taken_by_its_id(self):
        tar = os.path.join(self.dir, "esp32.tar")
        self.daemon((self.tag, IMAGE_ID))
        r = self.run_cache("save", "esp32", tar)
        self.assertEqual((r.returncode, r.stdout), (0, IMAGE_ID + "\n"), r.stderr)
        self.daemon()
        r = self.run_cache("pull", "esp32", IMAGE_TAR=tar, IMAGE_ID=IMAGE_ID)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(self.held(), IMAGE_ID)

    def test_another_id_is_refused(self):
        tar = os.path.join(self.dir, "esp32.tar")
        self.daemon((self.tag, OTHER_ID))
        self.assertEqual(self.run_cache("save", "esp32", tar).returncode, 0)
        for want in (IMAGE_ID, ""):
            with self.subTest(want=want):
                self.daemon()
                r = self.run_cache("pull", "esp32", IMAGE_TAR=tar, IMAGE_ID=want)
                self.assertNotEqual(r.returncode, 0)
                self.assertIn("not the builder's", r.stderr)

    def test_nothing_to_save_fails(self):
        r = self.run_cache("save", "esp32", os.path.join(self.dir, "esp32.tar"))
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("no %s to save" % self.tag, r.stderr)

    def test_resolve_prints_the_digest_of_mains_tag_or_misses(self):
        r = self.run_cache("resolve", "esp32", STUB_PUBLISHED=self.hash + "-main")
        self.assertEqual((r.returncode, r.stdout), (0, REF + "\n"), r.stderr)
        # A tag of another class is not main's.
        for published in ("", self.hash, self.hash + "-pr"):
            with self.subTest(published=published):
                r = self.run_cache("resolve", "esp32", STUB_PUBLISHED=published)
                self.assertEqual((r.returncode, r.stdout), (1, ""))

    def test_the_resolved_digest_is_what_is_pulled(self):
        r = self.run_cache("pull", "esp32", IMAGE_REF=REF, CI_CACHE_CLASS="main")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(self.held(), IMAGE_ID)
        with open(os.path.join(self.dir, "calls"), encoding="utf-8") as f:
            self.assertIn("docker pull -q %s\n" % REF, f.read())
        r = self.run_cache("pull", "esp32", IMAGE_REF="ghcr.io/o/r/toolchain@" + DIGEST, CI_CACHE_CLASS="main")
        self.assertNotEqual(r.returncode, 0, "another family's digest was taken")


if __name__ == "__main__":
    unittest.main()
