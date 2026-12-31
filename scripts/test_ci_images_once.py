# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""One CI run builds the esp32 image at most once.

The image is 10 GB and takes 8 to 22 minutes to build. preflight looks for
main's published build of the same inputs; the esp32-image job builds it when
there is none; every other job takes one of the two, or fails and says which
job was to build it. The runs of a runner host share its daemon, so a tag may
name another run's image from one step to the next: what a job hands over and
what it runs is named by its image id. These tests read the workflow files and
hold:

  Build    which jobs can build the image, in every workflow
  Handover what a job that uses the image is given, and what it does without
  Steps    the builder's and the consumers' own steps, run on a stub docker
  Optee    each job that needs the optee image builds it once per run and host
  Gate     CI Gate's verdict on the builder
  Publish  who writes main's tag, and when
  Cache    scripts/ci-image-cache.sh for the esp32 family, on a stub docker

Standard library only. Run: python3 scripts/test_ci_images_once.py
"""

import glob
import gzip
import hashlib
import os
import re
import shutil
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
    whole-set targets of mk/docker.mk build or take it with the others.
    ensure-image.sh --look names the target, and only looks."""
    script = re.sub(r"ensure-image\.sh --look docker-build-esp32\b", "", script)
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
        # The nightly scan is a run of one job: it takes the image and, with
        # none to take, builds it (test_one_job_of_each_workflow_...).
        self.assertEqual(found, USERS | {("scans.yml", "scans")})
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
                    turn = os.path.join(d, "turn")
                    # The turn of a job that never downloads ends by its bound.
                    r = v190.bash(steps["esp32_held"]["run"], REPO, dict(
                        os.environ, PATH=d + os.pathsep + os.environ["PATH"], IMAGE_ID=IMAGE_ID, GITHUB_OUTPUT=out,
                        CI_HOST_CACHE=d, IMAGE_TURN_FILE=turn, IMAGE_TURN_MAX="1"))
                    self.assertEqual(r.returncode, 0, r.stderr)
                    with open(out, encoding="utf-8") as f:
                        self.assertEqual(f.read(), "held=%s\n" % want)
                    self.assertEqual(steps["esp32_held"]["env"]["IMAGE_TURN_FILE"],
                                     job["steps"][take]["env"]["IMAGE_TURN_FILE"])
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


# A docker daemon other runs use too. $STUB/images has lines `<name> <id>`,
# the last line of a name counts; an id is there once a line has it. After the
# build another run moves the shared tag to its own image, $STUB_OTHER.
STUB_SHARED_DOCKER = r"""#!/usr/bin/env bash
id_of() { awk -v n="$1" '$1 == n || $2 == n { id = $2 } END { if (id == "") exit 1; print id }' "$STUB/images"; }
echo "docker $*" >> "$STUB/calls"
case "$1 $2" in
  "image inspect")
    id=$(id_of "${*: -1}") || exit 1
    case "$*" in *'{{.Id}}'*) echo "$id" ;; *) echo '{}' ;; esac ;;
  "image rm") for n in "${@:3}"; do echo "$n" >> "$STUB/removed"; done ;;
  "history "*) echo "history of $(id_of "${*: -1}")" >> "$STUB/checked"; echo "RUN ${STUB_LAYER:-true}" ;;
  "save -o") echo "$(id_of "$4")" > "$3" ;;
  "load -q") echo "loaded $(gzip -dc "$4" 2>/dev/null || cat "$4")" >> "$STUB/images" ;;
  "tag "*) echo "$3 $(id_of "$2")" >> "$STUB/images" ;;
  "create --pull")
    [ "$4" = --name ] && ! grep -q "^$5 " "$STUB/containers" || exit 1
    echo "$5 $(id_of "${*: -2:1}")" >> "$STUB/containers" ;;
  "inspect -f") [ "$3" = '{{.Image}}' ] && sed -n "s/^$4 //p" "$STUB/containers" | grep . ;;
  "ps -aq") ;;
  "build "* | "buildx build")
    name=
    while [ $# -gt 0 ]; do
      case $1 in
        -t) name=$2 ;;
        --secret) case $2 in id=gomodauth,src=*) cp "${2#*src=}" "$STUB/secret"; stat -c %a "${2#*src=}" > "$STUB/mode" ;; esac ;;
      esac
      shift
    done
    [ -z "${STUB_BUILD_FAILS:-}" ] || exit 7
    echo "$name $STUB_BUILT" >> "$STUB/images" ;;
  *) echo "stub docker: $*" >&2; exit 99 ;;
esac
"""


class Steps(unittest.TestCase):
    """The steps as they stand in the workflow, with only docker replaced."""

    BUILDERS = ("ci.yml", "esp32-qemu-dispatch.yml")
    CREDENTIAL = "https://user:not-a-real-token@forge.example/"

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name
        written_exec(os.path.join(self.dir, "docker"), STUB_SHARED_DOCKER)
        clean = {k: v for k, v in os.environ.items()
                 if not k.startswith(("IMAGE_", "GIT_CONFIG_", "MAKE", "GITHUB_", "CI_"))
                 and k not in ("ESP32_IMAGE", "DEVCACHE_GOPROXY", "GOPRIVATE", "GHCR_TOKEN", "MODULE_ENV_FILE")}
        self.env = dict(clean, PATH=self.dir + os.pathsep + os.environ["PATH"], STUB=self.dir, STUB_BUILT=IMAGE_ID,
                        RUNNER_TEMP=self.dir, CI_HOST_CACHE=self.dir, GITHUB_SERVER_URL=v190.GITHUB,
                        GITHUB_REPOSITORY="o/r", GITHUB_RUN_ID="7", GITHUB_RUN_ATTEMPT="1",
                        RUNNER_ENVIRONMENT="github-hosted", CI_IMAGE_RUN_TAG="1", IMAGE_CLASS="pr",
                        IMAGE_BUILD_ID="7-1-esp32-image", CI_CACHE_CLASS="pr",
                        GITHUB_OUTPUT=self.path("output"), GITHUB_ENV=self.path("env"))
        self.tag = subprocess.run(["make", "-s", "esp32-image"], cwd=REPO, env=self.env, capture_output=True,
                                  text=True, timeout=60, check=True).stdout.strip()
        self.clear()

    def path(self, name):
        return os.path.join(self.dir, name)

    def clear(self):
        for name in ("calls", "removed", "checked", "secret", "mode", "output", "env", "images", "containers"):
            with open(self.path(name), "w", encoding="utf-8"):
                pass

    def read(self, name):
        with open(self.path(name), encoding="utf-8") as f:
            return f.read()

    def another_run_moves_the_tag(self):
        with open(self.path("images"), "a", encoding="utf-8") as f:
            f.write("%s %s\n" % (self.tag, OTHER_ID))

    def run_step(self, step, **env):
        return v190.bash(str(step["run"]), REPO, dict(self.env, **env))

    def builder(self, name):
        """(the build, the handover, the teardown) of the job that builds."""
        steps = jobs_of(name)[BUILDER]["steps"]
        build = [s for s in steps if "docker-build-esp32" in str(s.get("run", ""))]
        self.assertEqual(len(build), 1)
        last = steps[-1]
        self.assertEqual(last.get("if"), "always()", "%s: a failed job leaves its name and file" % name)
        return build[0], next(s for s in steps if s.get("id") == "save"), last

    def test_the_builder_exports_its_own_build_when_another_run_moves_the_tag(self):
        for name in self.BUILDERS:
            with self.subTest(workflow=name):
                self.clear()
                build, save, last = self.builder(name)
                r = self.run_step(build)
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.another_run_moves_the_tag()
                r = self.run_step(save)
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertIn("id=%s\n" % IMAGE_ID, self.read("output"))
                # The history checked and the file written are that image's.
                self.assertEqual(set(self.read("checked").splitlines()), {"history of " + IMAGE_ID})
                with gzip.open(self.path("handoff-esp32/esp32.tar.gz"), "rt") as f:
                    self.assertEqual(f.read(), IMAGE_ID + "\n")
                self.assertEqual(self.run_step(last).returncode, 0)
                self.assertIn(self.tag + "-7-1-esp32-image", self.read("removed").splitlines())
                self.assertNotIn(self.tag, self.read("removed").splitlines())
                self.assertFalse(os.path.exists(self.path("handoff-esp32")))

    def record(self, image):
        """The name of this run's record of the image on a pool host."""
        return "r-ci-built-7-1-" + hashlib.sha256(image.encode()).hexdigest()[:16]

    def on_a_pool_host(self, trust, **env):
        """ci.yml's build and handover there; another run moves the tag between."""
        env = dict(env, RUNNER_ENVIRONMENT="self-hosted", CI_CACHE_CLASS=trust)
        build, save, _ = self.builder("ci.yml")
        r = self.run_step(build, **env)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.another_run_moves_the_tag()
        return self.run_step(save, **env)

    def test_the_builder_hands_its_own_build_over_on_a_pool_host(self):
        for trust in ("pr", "mq", "main"):
            with self.subTest(trust=trust):
                self.clear()
                shutil.rmtree(self.path("ci-image-once-7-1"), ignore_errors=True)
                r = self.on_a_pool_host(trust)
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertIn("id=%s\n" % IMAGE_ID, self.read("output"))
                self.assertEqual(set(self.read("checked").splitlines()), {"history of " + IMAGE_ID})
                with gzip.open(self.path("handoff-esp32/esp32.tar.gz"), "rt") as f:
                    self.assertEqual(f.read(), IMAGE_ID + "\n")
                # A pull request run's other jobs there find it; a main or
                # merge_group job reads no record, so it leaves none.
                self.assertEqual("%s %s" % (self.record(self.tag), IMAGE_ID) in self.read("containers").splitlines(),
                                 trust == "pr")

    def test_an_image_that_fails_the_check_is_not_recorded_for_the_run(self):
        r = self.on_a_pool_host("pr", STUB_LAYER="curl http://10.0.0.5/x")
        self.assertNotEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("refusing to save it", r.stderr)
        self.assertNotIn(self.record(self.tag) + " ", self.read("containers"))
        self.assertEqual(self.read("output"), "")

    def test_the_builder_refuses_a_file_that_is_not_its_build(self):
        with open(self.path("containers"), "w", encoding="utf-8") as f:
            f.write("%s %s\n" % (self.record(self.tag + "-7-1-esp32-image"), OTHER_ID))
        r = self.on_a_pool_host("pr")
        self.assertNotEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("the file holds %s, not this job's build %s" % (OTHER_ID, IMAGE_ID), r.stdout)
        self.assertEqual(self.read("output"), "")

    def test_the_builder_passes_the_module_credentials_as_a_secret_and_removes_them(self):
        module = {"GOPRIVATE": "forge.example/*", "GIT_CONFIG_COUNT": "1",
                  "GIT_CONFIG_KEY_0": "url.%s.insteadOf" % self.CREDENTIAL,
                  "GIT_CONFIG_VALUE_0": "https://forge.example/"}
        for name in self.BUILDERS:
            for fails in ("", "1"):
                with self.subTest(workflow=name, build_fails=fails):
                    self.clear()
                    build, _, last = self.builder(name)
                    r = self.run_step(build, STUB_BUILD_FAILS=fails, **module)
                    self.assertEqual(r.returncode == 0, not fails, r.stdout + r.stderr)
                    self.assertEqual(self.read("secret"), "".join("%s=%s\n" % kv for kv in module.items()))
                    self.assertEqual(self.read("mode"), "600\n")
                    self.assertNotIn("not-a-real-token", self.read("calls") + r.stdout + r.stderr)
                    self.assertEqual(self.run_step(last).returncode, 0)
                    self.assertFalse(os.path.exists(self.path("gomodauth.env")))

    def test_a_consumer_goes_on_by_the_id_when_another_run_has_the_tag(self):
        for name, jid in sorted(USERS):
            with self.subTest(job=jid):
                self.clear()
                with open(self.path("images"), "a", encoding="utf-8") as f:
                    f.write("build %s\n" % IMAGE_ID)
                self.another_run_moves_the_tag()
                steps = jobs_of(name)[jid]["steps"]
                at = next(i for i, s in enumerate(steps) if takes(str(s.get("run", ""))))
                id_file = str((steps[at].get("env") or {}).get("IMAGE_ID_FILE", ""))
                self.assertEqual(id_file, v190.OPEN + " runner.temp }}/esp32-image-id")
                r = self.run_step(steps[at], IMAGE_BUILD="never", IMAGE_ID=IMAGE_ID,
                                  IMAGE_ID_FILE=self.path("esp32-image-id"))
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertEqual(self.read("env"), "ESP32_IMAGE=%s\n" % IMAGE_ID)
                # From here on the job names the image by that variable alone.
                for step in steps[at + 1:]:
                    self.assertNotIn("esp32-image)", str(step.get("run", "")))
                    self.assertNotIn("ESP32_IMAGE", step.get("env") or {})


class Optee(unittest.TestCase):
    JOBS = {("ci.yml", "optee-stack"), ("ci.yml", "optee")}

    def test_a_job_builds_the_image_only_through_the_helper_and_under_its_name(self):
        found = set()
        for name, wf in workflows().items():
            for jid, job in (wf.get("jobs") or {}).items():
                for step, script in scripts_of(job):
                    lines = [l for l in script.splitlines() if re.search(r"\bdocker-(image|build)-optee\b", l)]
                    if not lines:
                        continue
                    found.add((name, jid))
                    self.assertEqual(len(lines), 1, jid)
                    m = re.fullmatch(r'\s*scripts/ci-image-once\.sh build --own "\$(\w+)" -- make docker-image-optee '
                                     r'\$\{bp:\+"\$bp"\} OPTEE_IMAGE="\$(\w+)"', lines[0])
                    self.assertIsNotNone(m, "%s: %s" % (jid, lines[0]))
                    self.assertEqual(m[1], m[2])
                    self.assertIn('%s=$(scripts/ci-image-once.sh tag "$(make -s optee-image)")' % m[1], script)
                    self.assertTrue("export OPTEE_IMAGE\n" in script or
                                    'echo "OPTEE_IMAGE=$%s" >> "$GITHUB_ENV"' % m[1] in script,
                                    "%s: the later commands do not get the name" % jid)
        self.assertEqual(found, self.JOBS)

    def test_no_step_names_the_image_by_the_shared_tag(self):
        for name, jid in sorted(self.JOBS):
            for _, script in scripts_of(jobs_of(name)[jid]):
                for line in script.splitlines():
                    if "make -s optee-image" in line:
                        self.assertIn("ci-image-once.sh tag", line, jid)

    def test_the_runs_of_a_host_do_not_share_a_name(self):
        for name in ("ci.yml", "esp32-qemu-dispatch.yml", "nightly.yml", "scans.yml"):
            with self.subTest(workflow=name):
                env = workflows()[name].get("env") or {}
                self.assertEqual(str(env.get("CI_IMAGE_RUN_TAG")), "1")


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
