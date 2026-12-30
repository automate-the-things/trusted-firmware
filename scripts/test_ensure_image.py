# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for scripts/ensure-image.sh, the toolchain image's front door.

Before every CI job that needs a devcontainer image, ensure-image.sh decides
whether to build it: the image on the daemon wins, then a trusted image on the
daemon (tagged as the image), then on github.com with GHCR_TOKEN set main's
build of the same content hash from ghcr.io (scripts/ci-image-cache.sh pull
<family>), then with IMAGE_PULL=1 the registry (the image, then the trusted
one), and `make <target>` last; with IMAGE_PUSH=1 a built
image and its cache tag are pushed, and a refused push only warns. These
tests copy the real script into a temporary directory beside a fake
docker-tag.sh, put a fake docker and a fake make first on PATH (no daemon, no
build), and hold the script to that order through the one log every fake
writes its argv to.
"""

import fcntl
import os
import shutil
import stat
import subprocess
import tempfile
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
# ENSURE_IMAGE_SCRIPT points the suite at a scratch copy, for a mutation run
# only; CI and `make scripts-test` test the script in the repo.
SCRIPT = os.environ.get("ENSURE_IMAGE_SCRIPT") or os.path.join(HERE, "ensure-image.sh")

IMAGE = "tf-toolchain:h-abc"
TRUSTED = "registry.invalid/main/tf-toolchain:h-abc"
CACHE = "registry.invalid/pr/tf-toolchain:cache"
TARGET = "docker-build-toolchain"

# The fake docker: `image inspect REF` finds REF when it is in $FAKE_HAVE,
# `pull -q REF` gets it when it is in $FAKE_PULL, `push -q REF` is accepted
# when it is in $FAKE_PUSH (each a space-separated list). Every call is logged.
# `image inspect -f {{.Id}} REF` prints the id $FAKE_IDS (`<ref>=<id>` words)
# gives REF; `tag` and `image rm` do nothing.
FAKE_DOCKER = r"""#!/usr/bin/env bash
echo "docker $*" >> "$FAKE_LOG"
listed() { local r; for r in $2; do [ "$r" = "$1" ] && return 0; done; return 1; }
case "$1 $2" in
  "image inspect")
    if [ "$3" = -f ]; then
      [ "$4" = '{{.Id}}' ] || exit 99
      for w in ${FAKE_IDS:-}; do case $5 in ${w%%=*}) echo "${w#*=}"; exit 0 ;; esac; done
      exit 1
    fi
    listed "$3" "${FAKE_HAVE:-} $(cat "${FAKE_HAVE_FILE:-/dev/null}" 2>/dev/null)" ;;
  "tag "* | "image rm") ;;
  "pull -q") listed "$3" "${FAKE_PULL:-}" ;;
  "push -q") listed "$3" "${FAKE_PUSH:-}" ;;
  *) exit 99 ;;
esac
"""

FAKE_MAKE = r"""#!/usr/bin/env bash
echo "make $*" >> "$FAKE_LOG"
exit "${FAKE_MAKE_RC:-0}"
"""

FAKE_TAG = r"""#!/usr/bin/env bash
echo "docker-tag.sh $*" >> "$FAKE_LOG"
"""

# The fake ci-image-cache.sh: `pull <family>` logs its argv and the handover
# variables it sees, and succeeds (leaving $FAKE_GHCR_IMAGE on the fake
# daemon by appending it to the have list file) when $FAKE_GHCR is 1.
FAKE_CACHE = r"""#!/usr/bin/env bash
echo "ci-image-cache.sh $* ref=${IMAGE_REF:-} tar=${IMAGE_TAR:-} id=${IMAGE_ID:-}" >> "$FAKE_LOG"
echo "${ESP32_IMAGE:-}" >> "$FAKE_LOG.names"
echo "${CI_IMAGE_RUN_TAG:-}" >> "$FAKE_LOG.runtag"
[ "${FAKE_GHCR:-0}" = 1 ] || exit 1
[ -z "${FAKE_GHCR_IMAGE:-}" ] || echo "$FAKE_GHCR_IMAGE" >> "$FAKE_HAVE_FILE"
"""

FAKE_ONCE = r"""#!/usr/bin/env bash
echo "ci-image-once.sh $*" >> "$FAKE_LOG"
exit "${FAKE_ONCE_RC:-0}"
"""


def _write_exec(path, body):
    with open(path, "w", encoding="utf-8") as f:
        f.write(body)
    os.chmod(path, os.stat(path).st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)


class EnsureImageTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        root = self._tmp.name
        self.bin = os.path.join(root, "bin")
        self.scripts = os.path.join(root, "scripts")
        os.mkdir(self.bin)
        os.mkdir(self.scripts)
        self.log = os.path.join(root, "calls.log")
        # Read fresh on every case, so the copy is the script as it is now.
        self.script = os.path.join(self.scripts, "ensure-image.sh")
        shutil.copyfile(SCRIPT, self.script)
        _write_exec(os.path.join(self.scripts, "docker-tag.sh"), FAKE_TAG)
        _write_exec(os.path.join(self.scripts, "ci-image-cache.sh"), FAKE_CACHE)
        _write_exec(os.path.join(self.scripts, "ci-image-once.sh"), FAKE_ONCE)
        self.have_file = os.path.join(root, "have")
        _write_exec(os.path.join(self.bin, "docker"), FAKE_DOCKER)
        _write_exec(os.path.join(self.bin, "make"), FAKE_MAKE)

    def run_script(self, *args, have=(), pull=(), push=(), make_rc=0, **env):
        clean = {
            k: v
            for k, v in os.environ.items()
            if k not in ("IMAGE_PULL", "IMAGE_PUSH", "IMAGE_CACHE_REF", "GITHUB_SERVER_URL", "GHCR_TOKEN",
                         "IMAGE_REF", "IMAGE_TAR", "IMAGE_ID", "IMAGE_BUILD", "IMAGE_LOCK_WAIT",
                         "CI_CACHE_CLASS", "CI_HOST_CACHE", "GITHUB_ACTIONS", "IMAGE_ID_FILE",
                         "IMAGE_TURN_FILE", "IMAGE_TURN_MAX", "IMAGE_BUILD_ID", "ESP32_IMAGE",
                         "CI_IMAGE_RUN_TAG", "RUNNER_ENVIRONMENT", "GITHUB_RUN_ID", "GITHUB_RUN_ATTEMPT")
            and not k.startswith("FAKE_")
        }
        clean.update(
            PATH=self.bin + os.pathsep + os.environ.get("PATH", "/usr/bin:/bin"),
            FAKE_LOG=self.log,
            FAKE_HAVE=" ".join(have),
            FAKE_PULL=" ".join(pull),
            FAKE_PUSH=" ".join(push),
            FAKE_MAKE_RC=str(make_rc),
            FAKE_HAVE_FILE=self.have_file,
            CI_HOST_CACHE=self._tmp.name,
        )
        clean.update(env)
        proc = subprocess.run(
            ["bash", self.script, *args],
            env=clean,
            capture_output=True,
            text=True,
            timeout=30,
            check=False,
        )
        return proc, self.calls()

    def calls(self):
        if not os.path.exists(self.log):
            return []
        with open(self.log, encoding="utf-8") as f:
            return f.read().splitlines()

    def test_usage_without_target_and_image(self):
        for args in ((), (TARGET,)):
            with self.subTest(args=args):
                proc, calls = self.run_script(*args)
                self.assertEqual(proc.returncode, 2, proc.stderr)
                self.assertIn("usage:", proc.stderr)
                self.assertEqual(calls, [])

    def test_image_on_daemon_is_used_and_nothing_built(self):
        proc, calls = self.run_script(
            TARGET, IMAGE, TRUSTED, have=(IMAGE, TRUSTED), pull=(IMAGE, TRUSTED), IMAGE_PULL="1"
        )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(calls, [f"docker image inspect {IMAGE}"])
        self.assertIn("on the daemon, not built", proc.stdout)

    def test_trusted_on_daemon_is_tagged_as_image(self):
        proc, calls = self.run_script(TARGET, IMAGE, TRUSTED, have=(TRUSTED,))
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(
            calls,
            [
                f"docker image inspect {IMAGE}",
                f"docker image inspect {TRUSTED}",
                f"docker-tag.sh {TRUSTED} {IMAGE}",
            ],
        )

    def test_no_pull_without_image_pull(self):
        proc, calls = self.run_script(TARGET, IMAGE, TRUSTED, pull=(IMAGE, TRUSTED))
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(
            calls,
            [
                f"docker image inspect {IMAGE}",
                f"docker image inspect {TRUSTED}",
                f"make --no-print-directory {TARGET}",
            ],
        )

    def test_pull_image_from_registry(self):
        proc, calls = self.run_script(TARGET, IMAGE, TRUSTED, pull=(IMAGE, TRUSTED), IMAGE_PULL="1")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(
            calls,
            [
                f"docker image inspect {IMAGE}",
                f"docker image inspect {TRUSTED}",
                f"docker pull -q {IMAGE}",
            ],
        )

    def test_pull_falls_back_to_trusted(self):
        proc, calls = self.run_script(TARGET, IMAGE, TRUSTED, pull=(TRUSTED,), IMAGE_PULL="1")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(
            calls,
            [
                f"docker image inspect {IMAGE}",
                f"docker image inspect {TRUSTED}",
                f"docker pull -q {IMAGE}",
                f"docker pull -q {TRUSTED}",
                f"docker-tag.sh {TRUSTED} {IMAGE}",
            ],
        )

    def test_pull_misses_then_builds(self):
        proc, calls = self.run_script(TARGET, IMAGE, TRUSTED, IMAGE_PULL="1")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(
            calls,
            [
                f"docker image inspect {IMAGE}",
                f"docker image inspect {TRUSTED}",
                f"docker pull -q {IMAGE}",
                f"docker pull -q {TRUSTED}",
                f"make --no-print-directory {TARGET}",
            ],
        )

    def test_push_after_build_image_then_cache(self):
        proc, calls = self.run_script(
            TARGET, IMAGE, push=(IMAGE, CACHE), IMAGE_PUSH="1", IMAGE_CACHE_REF=CACHE
        )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(
            calls,
            [
                f"docker image inspect {IMAGE}",
                f"make --no-print-directory {TARGET}",
                f"docker push -q {IMAGE}",
                f"docker-tag.sh {IMAGE} {CACHE}",
                f"docker push -q {CACHE}",
            ],
        )
        self.assertNotIn("warn", proc.stdout)

    def test_refused_pushes_only_warn(self):
        proc, calls = self.run_script(TARGET, IMAGE, IMAGE_PUSH="1", IMAGE_CACHE_REF=CACHE)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(
            [c for c in calls if c.startswith("docker push")],
            [f"docker push -q {IMAGE}", f"docker push -q {CACHE}"],
        )
        for ref in (IMAGE, CACHE):
            self.assertIn(f"warn  push of {ref} refused", proc.stdout)

    def test_failed_build_fails_and_pushes_nothing(self):
        proc, calls = self.run_script(
            TARGET, IMAGE, push=(IMAGE, CACHE), make_rc=3, IMAGE_PUSH="1", IMAGE_CACHE_REF=CACHE
        )
        self.assertNotEqual(proc.returncode, 0)
        self.assertEqual(
            calls, [f"docker image inspect {IMAGE}", f"make --no-print-directory {TARGET}"]
        )

    # On github.com with GHCR_TOKEN: main's build of the content hash from
    # ghcr.io, after the daemon and before the forge registry and the build;
    # the family comes from the target, and the toolchain handover variables
    # never reach the lookup.
    def test_ghcr_hit_is_used_and_nothing_built(self):
        for family in ("toolchain", "esp32", "optee"):
            with self.subTest(family=family):
                if os.path.exists(self.log):
                    os.remove(self.log)
                if os.path.exists(self.have_file):
                    os.remove(self.have_file)
                proc, calls = self.run_script(
                    f"docker-build-{family}", IMAGE, pull=(IMAGE,), IMAGE_PULL="1",
                    GITHUB_SERVER_URL="https://github.com", GHCR_TOKEN="<stub>",
                    IMAGE_REF="ghcr.io/x/y@sha256:0", IMAGE_TAR="/t.tar", IMAGE_ID="sha256:1",
                    FAKE_GHCR="1", FAKE_GHCR_IMAGE=IMAGE,
                )
                self.assertEqual(proc.returncode, 0, proc.stderr)
                self.assertEqual(
                    calls,
                    [
                        f"docker image inspect {IMAGE}",
                        f"ci-image-cache.sh pull {family} ref= tar= id=",
                        f"docker image inspect {IMAGE}",
                    ],
                )
                self.assertIn("main's build from ghcr.io, not built", proc.stdout)

    def test_ghcr_miss_builds(self):
        proc, calls = self.run_script(
            "docker-build-esp32", IMAGE, GITHUB_SERVER_URL="https://github.com", GHCR_TOKEN="<stub>"
        )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(
            calls,
            [
                f"docker image inspect {IMAGE}",
                "ci-image-cache.sh pull esp32 ref= tar= id=",
                "make --no-print-directory docker-build-esp32",
            ],
        )

    def test_ghcr_pull_that_leaves_no_image_fails(self):
        proc, calls = self.run_script(
            "docker-build-optee", IMAGE, GITHUB_SERVER_URL="https://github.com", GHCR_TOKEN="<stub>", FAKE_GHCR="1"
        )
        self.assertNotEqual(proc.returncode, 0)
        self.assertFalse([c for c in calls if c.startswith("make")])

    def test_no_ghcr_without_token_or_off_github(self):
        for env in ({"GITHUB_SERVER_URL": "https://github.com"},
                    {"GITHUB_SERVER_URL": "https://forge.invalid", "GHCR_TOKEN": "<stub>"}):
            with self.subTest(env=env):
                if os.path.exists(self.log):
                    os.remove(self.log)
                proc, calls = self.run_script("docker-build-esp32", IMAGE, FAKE_GHCR="1", **env)
                self.assertEqual(proc.returncode, 0, proc.stderr)
                self.assertEqual(calls, [f"docker image inspect {IMAGE}", "make --no-print-directory docker-build-esp32"])

    def test_ghcr_not_asked_for_the_integration_image(self):
        proc, calls = self.run_script(
            "docker-build-it", IMAGE, GITHUB_SERVER_URL="https://github.com", GHCR_TOKEN="<stub>", FAKE_GHCR="1"
        )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(calls, [f"docker image inspect {IMAGE}", "make --no-print-directory docker-build-it"])

    # IMAGE_BUILD=never: a job that uses an image another job builds.
    def never(self, *args, **kw):
        for path in (self.log, self.have_file):
            if os.path.exists(path):
                os.remove(path)
        proc, calls = self.run_script("docker-build-esp32", *args, IMAGE_BUILD="never", **kw)
        self.assertFalse([c for c in calls if c.startswith("make")], "the job built the image")
        self.assertFalse([c for c in calls if c.startswith("docker push")])
        return proc, calls

    def refused(self, proc, *words):
        self.assertEqual(proc.returncode, 1, proc.stdout + proc.stderr)
        self.assertEqual(len(proc.stderr.splitlines()), 1, proc.stderr)
        for word in (IMAGE, "this job does not build it, the job esp32-image does", *words):
            self.assertIn(word, proc.stderr)

    def test_never_build_miss_fails_and_names_the_builder(self):
        github = {"GITHUB_SERVER_URL": "https://github.com", "GHCR_TOKEN": "<stub>"}
        for env in ({}, {"IMAGE_PULL": "1"}, github, {**github, "IMAGE_PULL": "1"}, {"IMAGE_PUSH": "1"}):
            with self.subTest(env=env):
                proc, _ = self.never(IMAGE, TRUSTED, **env)
                self.refused(proc)
        proc, _ = self.never(IMAGE, GITHUB_ACTIONS="true")
        self.assertTrue(proc.stderr.startswith("::error::"), proc.stderr)

    def test_never_build_still_takes_every_copy(self):
        github = {"GITHUB_SERVER_URL": "https://github.com", "GHCR_TOKEN": "<stub>"}
        for name, kw in {
            "daemon": {"have": (IMAGE,)},
            "trusted": {"have": (TRUSTED,)},
            "ghcr": {**github, "FAKE_GHCR": "1", "FAKE_GHCR_IMAGE": IMAGE},
            "registry": {"pull": (IMAGE,), "IMAGE_PULL": "1"},
        }.items():
            with self.subTest(copy=name):
                proc, _ = self.never(IMAGE, TRUSTED, **kw)
                self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)

    def test_unknown_build_switch_is_refused(self):
        proc, calls = self.run_script(TARGET, IMAGE, IMAGE_BUILD="no")
        self.assertEqual(proc.returncode, 2)
        self.assertEqual(calls, [])

    def handover(self, **kw):
        return self.never(IMAGE, TRUSTED, GITHUB_SERVER_URL="https://github.com", GHCR_TOKEN="<stub>", **kw)

    def test_handed_over_id_on_the_daemon_is_tagged_and_not_loaded(self):
        tar = os.path.join(self._tmp.name, "image.tar.gz")
        _write_exec(tar, "image")
        proc, calls = self.handover(have=("sha256:1", IMAGE), IMAGE_ID="sha256:1", IMAGE_TAR=tar)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(calls, ["docker image inspect sha256:1", f"docker-tag.sh sha256:1 {IMAGE}"])

    def test_handed_over_file_is_loaded_whatever_the_tag_names(self):
        tar = os.path.join(self._tmp.name, "image.tar.gz")
        _write_exec(tar, "image")
        proc, calls = self.handover(have=(IMAGE, TRUSTED), IMAGE_ID="sha256:1", IMAGE_TAR=tar, FAKE_GHCR="1")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(
            calls, ["docker image inspect sha256:1", f"ci-image-cache.sh pull esp32 ref= tar={tar} id=sha256:1",
                    f"docker-tag.sh sha256:1 {IMAGE}"]
        )
        # The file is looked up by the id: it needs to carry no tag.
        with open(self.log + ".names", encoding="utf-8") as f:
            self.assertEqual(f.read(), "sha256:1\n")
        proc, _ = self.handover(IMAGE_ID="sha256:1", IMAGE_TAR=tar)
        self.refused(proc, "sha256:1", "did not load")

    def test_handover_that_did_not_arrive_fails(self):
        for tar in ("", os.path.join(self._tmp.name, "absent.tar.gz")):
            with self.subTest(tar=tar):
                proc, calls = self.handover(have=(IMAGE, TRUSTED), IMAGE_ID="sha256:1", IMAGE_TAR=tar)
                self.refused(proc, "sha256:1", "download did not arrive")
                self.assertEqual(calls, ["docker image inspect sha256:1"])

    REF = "ghcr.io/x/y/esp32@sha256:2"
    PULL = f"ci-image-cache.sh pull esp32 ref={REF} tar= id="
    # What the daemon answers for the name a job pulls main's build under.
    PULLED = f"{IMAGE}-pull-*=sha256:9"

    def test_resolved_digest_is_pulled(self):
        proc, calls = self.handover(IMAGE_REF=self.REF, CI_CACHE_CLASS="pr", FAKE_GHCR="1", FAKE_IDS=self.PULLED)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn(self.PULL, calls)
        proc, _ = self.handover(IMAGE_REF=self.REF, CI_CACHE_CLASS="pr")
        self.refused(proc, self.REF)

    def test_a_pr_job_does_not_trust_a_tag_on_the_daemon(self):
        for have in ((IMAGE,), (TRUSTED,), (IMAGE, TRUSTED)):
            with self.subTest(have=have):
                ids = " ".join([*(f"{ref}=sha256:7" for ref in have), self.PULLED])
                proc, calls = self.handover(have=have, IMAGE_REF=self.REF, CI_CACHE_CLASS="pr",
                                            FAKE_GHCR="1", FAKE_IDS=ids)
                self.assertEqual(proc.returncode, 0, proc.stderr)
                self.assertIn(self.PULL, calls)
                # Pulled under a name no other job has, and the tag moved to it.
                with open(self.log + ".names", encoding="utf-8") as f:
                    own = f.read().splitlines()[-1]
                self.assertTrue(own.startswith(IMAGE + "-pull-"), own)
                self.assertEqual(calls[-2:], [f"docker-tag.sh sha256:9 {IMAGE}", f"docker image rm {own}"])
                proc, _ = self.handover(have=have, IMAGE_REF=self.REF, CI_CACHE_CLASS="pr")
                self.refused(proc, self.REF)

    def test_a_pr_job_uses_the_image_of_the_digest_without_a_pull(self):
        proc, calls = self.handover(have=(IMAGE,), IMAGE_REF=self.REF, CI_CACHE_CLASS="pr",
                                    FAKE_IDS=f"{IMAGE}=sha256:7 {self.REF}=sha256:9")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(calls, [f"docker image inspect -f {{{{.Id}}}} {self.REF}", f"docker-tag.sh sha256:9 {IMAGE}"])

    # Run tags: the id becomes this run's image, and no shared tag is set.
    RUN = {"CI_IMAGE_RUN_TAG": "1", "GITHUB_RUN_ID": "7", "GITHUB_RUN_ATTEMPT": "2"}

    def test_with_run_tags_the_image_is_recorded_and_no_shared_tag_is_set(self):
        tar = os.path.join(self._tmp.name, "image.tar.gz")
        _write_exec(tar, "image")
        ref = {"IMAGE_REF": self.REF, "CI_CACHE_CLASS": "pr"}
        for name, kw, want in (
                ("id on the daemon", {"have": ("sha256:1",), "IMAGE_ID": "sha256:1"}, "sha256:1"),
                ("id from the file", {"IMAGE_ID": "sha256:1", "IMAGE_TAR": tar, "FAKE_GHCR": "1"}, "sha256:1"),
                ("digest on the daemon", {**ref, "FAKE_IDS": f"{self.REF}=sha256:8"}, "sha256:8"),
                ("digest pulled", {**ref, "FAKE_GHCR": "1", "FAKE_IDS": self.PULLED}, "sha256:9")):
            with self.subTest(source=name):
                proc, calls = self.handover(**self.RUN, **kw)
                self.assertEqual(proc.returncode, 0, proc.stderr)
                self.assertIn(f"ci-image-once.sh record {IMAGE} {want}", calls)
                self.assertFalse([c for c in calls if c.startswith(("docker-tag.sh", "docker tag"))], calls)
                proc, _ = self.handover(**self.RUN, **kw, FAKE_ONCE_RC="1")
                self.refused(proc, "could not be kept on the daemon")

    def test_the_pull_under_a_name_of_the_jobs_own_leaves_no_run_tag(self):
        proc, _ = self.handover(**self.RUN, IMAGE_REF=self.REF, FAKE_GHCR="1", FAKE_IDS=self.PULLED)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        with open(self.log + ".runtag", encoding="utf-8") as f:
            self.assertEqual(f.read(), "\n")

    def test_a_hosted_runner_has_no_run_tag(self):
        proc, calls = self.handover(**self.RUN, RUNNER_ENVIRONMENT="github-hosted", have=("sha256:1",),
                                    IMAGE_ID="sha256:1")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(calls, ["docker image inspect sha256:1", f"docker-tag.sh sha256:1 {IMAGE}"])

    def test_a_registry_knows_the_shared_name_and_no_run_tag(self):
        mine = IMAGE + "-r7-2"
        proc, calls = self.run_script(TARGET, mine, **self.RUN, pull=(IMAGE,), IMAGE_PULL="1")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(calls, [f"docker image inspect {mine}", f"docker pull -q {IMAGE}",
                                 f"docker-tag.sh {IMAGE} {mine}"])
        os.remove(self.log)
        proc, calls = self.run_script(TARGET, mine, **self.RUN, push=(IMAGE,), IMAGE_PUSH="1")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(calls, [f"docker image inspect {mine}", f"make --no-print-directory {TARGET}",
                                 f"docker-tag.sh {mine} {IMAGE}", f"docker push -q {IMAGE}"])

    def test_main_and_queue_jobs_do_not_trust_a_tag_on_the_daemon(self):
        for cls in ("main", "mq", ""):
            with self.subTest(cls=cls):
                proc, calls = self.handover(have=(IMAGE, TRUSTED), IMAGE_REF=self.REF, CI_CACHE_CLASS=cls,
                                            FAKE_GHCR="1", FAKE_IDS=self.PULLED)
                self.assertEqual(proc.returncode, 0, proc.stderr)
                self.assertEqual(calls[0], self.PULL)

    def test_the_id_of_the_image_taken_is_written(self):
        out = os.path.join(self._tmp.name, "id")
        ref = {"IMAGE_REF": self.REF, "CI_CACHE_CLASS": "pr"}
        moved = f" {IMAGE}=sha256:7"   # the shared tag names another run's image
        for name, kw, want in (
                ("handed over", {"have": ("sha256:1",), "IMAGE_ID": "sha256:1", "FAKE_IDS": moved}, "sha256:1"),
                ("pulled", {**ref, "FAKE_GHCR": "1", "FAKE_IDS": self.PULLED + moved}, "sha256:9"),
                ("by digest", {**ref, "FAKE_IDS": f"{self.REF}=sha256:8" + moved}, "sha256:8"),
                ("under the tag", {"have": (IMAGE,), "FAKE_IDS": moved}, "sha256:7")):
            with self.subTest(source=name):
                proc, _ = self.handover(IMAGE_ID_FILE=out, **kw)
                self.assertEqual(proc.returncode, 0, proc.stderr)
                with open(out, encoding="utf-8") as f:
                    self.assertEqual(f.read(), want + "\n")
                os.remove(out)

    def test_jobs_of_one_host_take_turns_within_a_bound(self):
        lock = os.path.join(self._tmp.name, "tfw-image-esp32-h-abc.lock")
        with open(lock, "w", encoding="utf-8") as f:
            fcntl.flock(f, fcntl.LOCK_EX)
            proc, _ = self.handover(have=("sha256:1",), IMAGE_ID="sha256:1", IMAGE_LOCK_WAIT="0")
            self.assertEqual(proc.returncode, 0, proc.stderr)
            self.assertIn("no turn at", proc.stdout)
        proc, _ = self.handover(have=("sha256:1",), IMAGE_ID="sha256:1", IMAGE_LOCK_WAIT="0")
        self.assertNotIn("no turn at", proc.stdout)
        proc, _ = self.handover(have=("sha256:1",), IMAGE_ID="sha256:1", CI_HOST_CACHE="/nonexistent")
        self.assertEqual(proc.returncode, 0, proc.stderr)

    # --look: the turn is taken before the download, and kept until the load.
    def look(self, turn, **kw):
        proc, _ = self.run_script("--look", "docker-build-esp32", IMAGE, IMAGE_ID="sha256:1",
                                  IMAGE_TURN_FILE=turn, **kw)
        self.assertNotIn("usage:", proc.stderr)
        return proc

    def lock_is_free(self):
        with open(os.path.join(self._tmp.name, "tfw-image-esp32-h-abc.lock"), "a", encoding="utf-8") as f:
            try:
                fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                return False
        return True

    def wait_free(self):
        end = time.monotonic() + 20
        while not self.lock_is_free():
            self.assertLess(time.monotonic(), end, "the turn was not given back")

    def test_the_turn_covers_the_download_and_ends_with_the_load(self):
        turn, second = (os.path.join(self._tmp.name, n) for n in ("turn", "turn2"))
        self.assertEqual(self.look(turn, IMAGE_TURN_MAX="20").returncode, 1)
        self.assertFalse(self.lock_is_free(), "the job downloads without the turn")
        # Another job of the host waits, and after the bound goes on alone.
        proc = self.look(second, IMAGE_LOCK_WAIT="0")
        self.assertEqual(proc.returncode, 1)
        self.assertIn("no turn at", proc.stdout)
        self.assertFalse(os.path.exists(second))
        # The job that has the turn does not wait for itself, and ends it.
        tar = os.path.join(self._tmp.name, "image.tar.gz")
        _write_exec(tar, "image")
        proc, _ = self.handover(IMAGE_ID="sha256:1", IMAGE_TAR=tar, IMAGE_TURN_FILE=turn, FAKE_GHCR="1",
                                IMAGE_LOCK_WAIT="0")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertNotIn("no turn at", proc.stdout)
        self.wait_free()

    def test_the_turn_ends_when_the_download_did_not_arrive(self):
        turn = os.path.join(self._tmp.name, "turn")
        self.assertEqual(self.look(turn, IMAGE_TURN_MAX="20").returncode, 1)
        proc, _ = self.handover(IMAGE_ID="sha256:1", IMAGE_TURN_FILE=turn)
        self.refused(proc, "download did not arrive")
        self.wait_free()

    def test_a_turn_nobody_ends_is_bounded(self):
        self.assertEqual(self.look(os.path.join(self._tmp.name, "turn"), IMAGE_TURN_MAX="0.2").returncode, 1)
        self.wait_free()

    def test_look_finds_the_image_and_keeps_no_turn(self):
        turn = os.path.join(self._tmp.name, "turn")
        self.assertEqual(self.look(turn, have=("sha256:1",)).returncode, 0)
        self.assertFalse(os.path.exists(turn))
        # Without a lock directory the job downloads on its own.
        self.assertEqual(self.look(turn, CI_HOST_CACHE="/nonexistent").returncode, 1)
        self.assertFalse(os.path.exists(turn))
        proc, calls = self.run_script("--look", "docker-build-esp32", IMAGE)
        self.assertEqual(proc.returncode, 2)
        self.assertIn("usage:", proc.stderr)


if __name__ == "__main__":
    unittest.main()
