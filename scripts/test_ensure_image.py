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

SharedDaemonTest runs jobs side by side on one stub daemon with state, with
the real scripts/ci-image-once.sh.
"""

import hashlib
import json
import os
import select
import shutil
import signal
import stat
import subprocess
import sys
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
# gives REF; `tag` and `image rm` do nothing. It has no empty image and takes
# none, so there is no lock and each job goes on alone; those calls are not
# logged.
FAKE_DOCKER = r"""#!/usr/bin/env bash
case "$*" in *image-lock:base) exit 1 ;; esac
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
[ "$1" != built ] || exit "${FAKE_BUILT_RC:-1}"
exit "${FAKE_ONCE_RC:-0}"
"""


def _write_exec(path, body):
    with open(path, "w", encoding="utf-8") as f:
        f.write(body)
    os.chmod(path, os.stat(path).st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)


def clean_env():
    """This process's environment without what the script reads."""
    return {
        k: v
        for k, v in os.environ.items()
        if k not in ("GITHUB_SERVER_URL", "GHCR_TOKEN", "CI_CACHE_CLASS", "CI_HOST_CACHE", "GITHUB_ACTIONS",
                     "ESP32_IMAGE", "CI_IMAGE_RUN_TAG", "RUNNER_ENVIRONMENT", "GITHUB_RUN_ID",
                     "GITHUB_RUN_ATTEMPT", "GITHUB_REPOSITORY", "GITHUB_EVENT_NAME", "CI_STACK_PREFIX")
        and not k.startswith(("FAKE_", "IMAGE_"))
    }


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
        clean = clean_env()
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

    DIGEST = "sha256:" + "2" * 64
    REF = f"ghcr.io/x/y/esp32@{DIGEST}"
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

    # Run tags: the id becomes this run's image, and no shared tag is set.
    RUN = {"CI_IMAGE_RUN_TAG": "1", "GITHUB_RUN_ID": "7", "GITHUB_RUN_ATTEMPT": "2"}

    def test_a_pull_request_job_uses_the_image_its_run_recorded_for_the_digest_without_a_pull(self):
        proc, calls = self.handover(**self.RUN, have=(IMAGE,), IMAGE_REF=self.REF, CI_CACHE_CLASS="pr",
                                    FAKE_BUILT_RC="0", FAKE_IDS=f"{IMAGE}=sha256:7 {IMAGE}-r7-2=sha256:9")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(calls, [f"ci-image-once.sh built {IMAGE} {self.DIGEST}",
                                 f"docker image inspect -f {{{{.Id}}}} {IMAGE}-r7-2"])

    def test_main_and_queue_jobs_do_not_trust_a_record_on_the_daemon(self):
        for cls in ("main", "mq", ""):
            with self.subTest(cls=cls):
                proc, calls = self.handover(**self.RUN, have=(IMAGE,), IMAGE_REF=self.REF, CI_CACHE_CLASS=cls,
                                            FAKE_BUILT_RC="0", FAKE_GHCR="1",
                                            FAKE_IDS=f"{self.PULLED} {IMAGE}-r7-2=sha256:7")
                self.assertEqual(proc.returncode, 0, proc.stderr)
                self.assertEqual(calls[0], self.PULL)
                self.assertIn(f"ci-image-once.sh record {IMAGE} sha256:9 {self.DIGEST}", calls)
                self.assertFalse([c for c in calls if c.startswith("ci-image-once.sh built")], calls)

    def test_a_run_that_uses_another_image_than_the_digests_is_refused(self):
        proc, calls = self.handover(**self.RUN, IMAGE_REF=self.REF, FAKE_GHCR="1", FAKE_IDS=self.PULLED,
                                    FAKE_ONCE_RC="3")
        self.refused(proc, "already uses another image", self.REF)
        # Nothing keeps the image it pulled.
        self.assertTrue(calls[-1].startswith(f"docker image rm {IMAGE}-pull-"), calls)

    def test_with_run_tags_the_image_is_recorded_and_no_shared_tag_is_set(self):
        tar = os.path.join(self._tmp.name, "image.tar.gz")
        _write_exec(tar, "image")
        ref = {"IMAGE_REF": self.REF, "CI_CACHE_CLASS": "pr"}
        for name, kw, want in (
                ("id on the daemon", {"have": ("sha256:1",), "IMAGE_ID": "sha256:1"}, "sha256:1"),
                ("id from the file", {"IMAGE_ID": "sha256:1", "IMAGE_TAR": tar, "FAKE_GHCR": "1"}, "sha256:1"),
                ("digest pulled", {**ref, "FAKE_GHCR": "1", "FAKE_IDS": self.PULLED}, f"sha256:9 {self.DIGEST}")):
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
                ("by digest", {**ref, **self.RUN, "FAKE_BUILT_RC": "0",
                               "FAKE_IDS": f"{IMAGE}-r7-2=sha256:8" + moved}, "sha256:8"),
                ("under the tag", {"have": (IMAGE,), "FAKE_IDS": moved}, "sha256:7")):
            with self.subTest(source=name):
                proc, _ = self.handover(IMAGE_ID_FILE=out, **kw)
                self.assertEqual(proc.returncode, 0, proc.stderr)
                with open(out, encoding="utf-8") as f:
                    self.assertEqual(f.read(), want + "\n")
                os.remove(out)

    def test_look_needs_an_id(self):
        proc, calls = self.run_script("--look", "docker-build-esp32", IMAGE)
        self.assertEqual(proc.returncode, 2)
        self.assertIn("usage:", proc.stderr)
        self.assertEqual(calls, [])


# A daemon with state, in $DAEMON: the image names and loaded ids, and the
# containers by name. One call at a time changes it, so a name is given once.
# Each container made, refused or removed is a line in the fifo events. While
# the file `no-containers` is there, container calls fail (`fail`) or do not
# return (`hang`). `stub-load <name> <id>` stands for a load or pull.
DAEMON_DOCKER = r'''
import fcntl, hashlib, json, os, re, sys, time

root = os.environ["DAEMON"]
args = sys.argv[1:]
if args[0] in ("create", "inspect", "ps", "rm") and os.path.exists(root + "/no-containers"):
    with open(root + "/no-containers") as f:
        if f.read() == "hang":
            open(root + "/never").read()
    sys.exit(1)
lock = open(root + "/state.lock", "a")
fcntl.flock(lock, fcntl.LOCK_EX)
with open(root + "/state.json") as f:
    state = json.load(f)
images, loaded, containers = state["images"], state["loaded"], state["containers"]


def done(rc=0):
    with open(root + "/state.new", "w") as f:
        json.dump(state, f)
    os.replace(root + "/state.new", root + "/state.json")
    sys.exit(rc)


def event(text):
    with open(root + "/events", "w") as f:
        f.write(text + "\n")


def image(ref):
    if ref in images:
        return images[ref]
    held = [*images.values(), *loaded, *(c["image"] for c in containers.values())]
    return ref if ref in held else None


def container(ref):
    return next((n for n, c in containers.items() if ref in (n, c["id"])), None)


def option(name):
    return args[args.index(name) + 1]


if args[0] == "import":
    images[args[2]] = "sha256:" + hashlib.sha256(sys.stdin.buffer.read()).hexdigest()
    done()
if args[0] == "stub-load":
    (images.__setitem__(args[1], args[2]) if args[1] != args[2] else loaded.append(args[2]))
    done()
if args[:2] == ["image", "inspect"]:
    found = image(args[-1])
    if not found:
        sys.exit(1)
    print(found)
    done()
if args[:2] == ["image", "rm"]:
    done(0 if images.pop(args[2], None) else 1)
if args[0] == "tag":
    if not image(args[1]):
        sys.exit(1)
    images[args[2]] = image(args[1])
    done()
if args[0] == "create":
    assert args[1:3] == ["--pull", "never"] and args[-1] == "true", args
    name = option("--name")
    if name in containers or not image(args[-2]):
        event("refused " + name)
        sys.exit(1)
    state["made"] += 1
    containers[name] = {"id": "%064x" % state["made"], "image": image(args[-2]), "created": time.time()}
    print(containers[name]["id"])
    event("made " + name)
    done()
if args[0] == "inspect":
    rc = 0
    for ref in args[3:]:
        name = container(ref)
        if not name:
            rc = 1
            continue
        c = containers[name]
        print({"{{.Id}}": c["id"], "{{.Image}}": c["image"], "{{.Created}}": time.strftime(
            "%Y-%m-%dT%H:%M:%S.123456789Z", time.gmtime(c["created"]))}[args[2]])
    done(rc)
if args[0] == "ps":
    want = option("--filter")
    assert want.startswith("name="), args
    for name, c in containers.items():
        if re.search(want[len("name="):], name):
            print(name + " " + c["id"] if "--format" in args else c["id"])
    done()
if args[0] == "rm":
    rc = 0
    for ref in args[1:]:
        name = container(ref)
        if name:
            del containers[name]
            event("removed " + name)
        else:
            rc = 1
    done(rc)
sys.stderr.write("stub docker: %r\n" % args)
sys.exit(99)
'''

# Loads IMAGE_TAR's image, or pulls the digest under the name it is given. It
# says so in the fifo events and, where there is a fifo `gate`, waits for a
# line in it.
DAEMON_CACHE = r"""#!/usr/bin/env bash
set -eu
echo load >> "$DAEMON/loads"
echo loading > "$DAEMON/events"
[ ! -p "$DAEMON/gate" ] || read -r _ < "$DAEMON/gate"
[ -n "${IMAGE_TAR:-}" ] || [ ! -e "$DAEMON/registry-down" ] || exit 1
docker stub-load "$ESP32_IMAGE" "${IMAGE_ID:-$REGISTRY_ID}"
"""


class SharedDaemonTest(unittest.TestCase):
    """Jobs that share a daemon and nothing else."""

    PREFIX = "tf-x-ci-"
    LOCK = PREFIX + "turn-" + hashlib.sha256(IMAGE.encode()).hexdigest()[:16]
    ID = "sha256:" + "1" * 64
    MAIN = "sha256:" + "9" * 64
    REF = "ghcr.io/x/y/esp32@sha256:" + "2" * 64
    # A bound for what has to happen; nothing waits this long when it does.
    DEADLINE = 60

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = tmp.name
        self.daemon = os.path.join(self.root, "daemon")
        self.bin = os.path.join(self.root, "bin")
        self.scripts = os.path.join(self.root, "scripts")
        for d in (self.daemon, self.bin, self.scripts):
            os.mkdir(d)
        shutil.copyfile(SCRIPT, os.path.join(self.scripts, "ensure-image.sh"))
        shutil.copyfile(os.path.join(HERE, "ci-image-once.sh"), os.path.join(self.scripts, "ci-image-once.sh"))
        os.chmod(os.path.join(self.scripts, "ci-image-once.sh"), 0o755)
        _write_exec(os.path.join(self.scripts, "ci-image-cache.sh"), DAEMON_CACHE)
        _write_exec(os.path.join(self.bin, "docker"), f"#!{sys.executable} -I\n" + DAEMON_DOCKER)
        self.tar = os.path.join(self.root, "image.tar.gz")
        _write_exec(self.tar, "image")
        self.fresh_daemon()

    def fresh_daemon(self):
        for name in os.listdir(self.daemon):
            os.remove(os.path.join(self.daemon, name))
        self.put({"images": {}, "loaded": [], "containers": {}, "made": 0})
        self.events = self.fifo("events")
        self.seen = b""

    def fifo(self, name):
        path = os.path.join(self.daemon, name)
        os.mkfifo(path)
        # Open for both, so that no writer waits for a reader or the reverse.
        fd = os.open(path, os.O_RDWR | os.O_NONBLOCK)
        self.addCleanup(os.close, fd)
        return fd

    def put(self, state):
        with open(os.path.join(self.daemon, "state.json"), "w", encoding="utf-8") as f:
            json.dump(state, f)

    def state(self):
        with open(os.path.join(self.daemon, "state.json"), encoding="utf-8") as f:
            return json.load(f)

    def turns(self):
        return sorted(n for n in self.state()["containers"] if n.startswith(self.LOCK))

    def leave(self, **ages):
        """Containers another job left, `ages` seconds ago; `lock` and `beat0` or `beat1`."""
        state = self.state()
        for n, (what, age) in enumerate(ages.items()):
            name = self.LOCK if what == "lock" else f"{self.LOCK}-{what}"
            state["containers"][name] = {"id": "%064x" % (0xdead00 + n), "image": "sha256:0",
                                         "created": time.time() - age}
        self.put(state)

    def loads(self):
        path = os.path.join(self.daemon, "loads")
        if not os.path.exists(path):
            return 0
        with open(path, encoding="utf-8") as f:
            return len(f.readlines())

    def wait_event(self, want, but=()):
        """Read events up to `want`; an event of `but` before it fails."""
        end = time.monotonic() + self.DEADLINE
        while True:
            while b"\n" in self.seen:
                line, self.seen = self.seen.split(b"\n", 1)
                if line.decode() == want:
                    return
                self.assertNotIn(line.decode(), but)
            left = end - time.monotonic()
            self.assertGreater(left, 0, f"no event '{want}'")
            if select.select([self.events], [], [], left)[0]:
                self.seen += os.read(self.events, 65536)

    def job(self, name, *args, **env):
        """Start a job; each has a host cache and a temporary directory of its own."""
        own = os.path.join(self.root, name)
        os.makedirs(os.path.join(own, "cache"), exist_ok=True)
        full = clean_env()
        full.update(PATH=self.bin + os.pathsep + os.environ.get("PATH", "/usr/bin:/bin"), DAEMON=self.daemon,
                    REGISTRY_ID=self.MAIN, CI_STACK_PREFIX=self.PREFIX, CI_HOST_CACHE=os.path.join(own, "cache"),
                    RUNNER_TEMP=own, GITHUB_SERVER_URL="https://github.com", IMAGE_BUILD="never",
                    CI_IMAGE_RUN_TAG="1", GITHUB_RUN_ID="7", GITHUB_RUN_ATTEMPT="2", IMAGE_LOCK_POLL="0.1",
                    IMAGE_ID_FILE=os.path.join(own, "id"))
        full.update(env)
        proc = subprocess.Popen(["bash", os.path.join(self.scripts, "ensure-image.sh"), *args, "docker-build-esp32", IMAGE],
                                env=full, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                                start_new_session=True)
        self.addCleanup(self.stop, proc)
        return proc

    @staticmethod
    def stop(proc):
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        proc.wait()
        proc.stdout.close()
        proc.stderr.close()

    def end(self, proc, rc=0):
        out, err = proc.communicate(timeout=self.DEADLINE)
        self.assertEqual(proc.returncode, rc, out + err)
        return out + err

    def taken(self, name):
        with open(os.path.join(self.root, name, "id"), encoding="utf-8") as f:
            return f.read().strip()

    def test_the_second_job_of_a_pull_request_run_needs_no_registry(self):
        env = {"IMAGE_REF": self.REF, "CI_CACHE_CLASS": "pr"}
        self.end(self.job("a", **env))
        with open(os.path.join(self.daemon, "registry-down"), "w", encoding="utf-8"):
            pass
        self.end(self.job("b", **env))
        self.assertEqual((self.taken("a"), self.taken("b"), self.loads()), (self.MAIN, self.MAIN, 1))
        # Another run has no record: it asks the registry.
        self.assertIn("could not be pulled", self.end(self.job("c", GITHUB_RUN_ID="8", **env), rc=1))

    def test_every_job_of_a_main_or_queue_run_pulls_by_digest(self):
        for cls in ("main", "mq"):
            with self.subTest(cls=cls):
                self.fresh_daemon()
                env = {"IMAGE_REF": self.REF, "CI_CACHE_CLASS": cls}
                self.end(self.job("a", **env))
                self.end(self.job("b", **env))
                self.assertEqual((self.taken("a"), self.taken("b"), self.loads()), (self.MAIN, self.MAIN, 2))
                with open(os.path.join(self.daemon, "registry-down"), "w", encoding="utf-8"):
                    pass
                self.assertIn("could not be pulled", self.end(self.job("c", **env), rc=1))

    def test_a_run_does_not_mix_two_images(self):
        self.end(self.job("a", IMAGE_REF=self.REF))
        said = self.end(self.job("b", IMAGE_REF=self.REF[:-1] + "3", REGISTRY_ID=self.ID), rc=1)
        self.assertIn("already uses another image", said)
        self.assertEqual({n: i for n, i in self.state()["images"].items() if n.startswith(IMAGE)},
                         {IMAGE + "-r7-2": self.MAIN})

    def test_jobs_with_no_directory_in_common_load_once(self):
        for what, env, want in (("file", {"IMAGE_ID": self.ID, "IMAGE_TAR": self.tar}, self.ID),
                                ("registry", {"IMAGE_REF": self.REF, "CI_CACHE_CLASS": "pr"}, self.MAIN)):
            with self.subTest(source=what):
                self.fresh_daemon()
                gate = self.fifo("gate")
                first = self.job("a", **env)
                self.wait_event("loading")
                second = self.job("b", **env)
                self.wait_event("refused " + self.LOCK, but=("loading",))
                os.write(gate, b"go\n")
                self.end(first)
                self.assertNotIn("no turn at", self.end(second))
                self.assertEqual((self.taken("a"), self.taken("b"), self.loads()), (want, want, 1))
                self.assertEqual(self.turns(), [])

    def test_a_long_load_always_shows_a_sign_of_life(self):
        gate = self.fifo("gate")
        job = self.job("a", IMAGE_ID=self.ID, IMAGE_TAR=self.tar, IMAGE_LOCK_BEAT="1")
        self.wait_event(f"made {self.LOCK}-beat0")
        self.wait_event(f"made {self.LOCK}-beat1", but=(f"removed {self.LOCK}-beat0",))
        self.wait_event(f"removed {self.LOCK}-beat0", but=(f"removed {self.LOCK}-beat1",))
        os.write(gate, b"go\n")
        self.end(job)
        self.assertEqual(self.turns(), [])

    def test_a_dead_holders_lock_goes(self):
        for ages in ({"lock": 400}, {"lock": 900, "beat0": 400, "beat1": 430}):
            with self.subTest(ages=ages):
                self.fresh_daemon()
                self.leave(**ages)
                said = self.end(self.job("a", IMAGE_ID=self.ID, IMAGE_TAR=self.tar))
                self.assertIn("removed the lock", said)
                self.assertEqual((self.loads(), self.turns()), (1, []))

    def test_a_live_lock_stays_and_the_wait_has_a_bound(self):
        for ages in ({"lock": 200}, {"lock": 900, "beat0": 20}, {"lock": 900, "beat0": 400, "beat1": 20}):
            with self.subTest(ages=ages):
                self.fresh_daemon()
                self.leave(**ages)
                before = self.turns()
                said = self.end(self.job("a", IMAGE_ID=self.ID, IMAGE_TAR=self.tar, IMAGE_LOCK_WAIT="0"))
                self.assertIn("no turn at", said)
                self.assertEqual((self.loads(), self.turns()), (1, before))

    def test_a_killed_job_gives_the_turn_back(self):
        self.fifo("gate")
        job = self.job("a", IMAGE_ID=self.ID, IMAGE_TAR=self.tar, IMAGE_LOCK_BEAT="1")
        self.wait_event("loading")
        self.assertIn(self.LOCK, self.turns())
        job.kill()
        job.wait(timeout=self.DEADLINE)
        self.wait_event("removed " + self.LOCK)

    def test_a_daemon_that_gives_no_lock_does_not_stop_the_job(self):
        for how in ("fail", "hang"):
            for args, rc in (((), 0), (("--look",), 1)):
                with self.subTest(how=how, args=args):
                    self.fresh_daemon()
                    if how == "hang":
                        self.fifo("never")
                    with open(os.path.join(self.daemon, "no-containers"), "w", encoding="utf-8") as f:
                        f.write(how)
                    # Without run tags no container is needed but the lock.
                    tag = os.path.join(self.scripts, "docker-tag.sh")
                    _write_exec(tag, '#!/bin/sh\nexec docker tag "$@"\n')
                    said = self.end(self.job("a", *args, IMAGE_ID=self.ID, IMAGE_TAR=self.tar, CI_IMAGE_RUN_TAG="",
                                             IMAGE_LOCK_CMD_TIMEOUT="1", IMAGE_LOCK_WAIT="600"), rc=rc)
                    self.assertIn("no turn at", said)
                    self.assertEqual(self.loads(), 0 if args else 1)

    def test_a_hosted_runner_takes_no_lock(self):
        self.leave(lock=1)
        _write_exec(os.path.join(self.scripts, "docker-tag.sh"), '#!/bin/sh\nexec docker tag "$@"\n')
        said = self.end(self.job("a", IMAGE_ID=self.ID, IMAGE_TAR=self.tar, RUNNER_ENVIRONMENT="github-hosted"))
        self.assertNotIn("no turn at", said)
        self.assertEqual(self.loads(), 1)

    # --look: the turn is taken before the download, and kept until the load.
    def look(self, name, rc=1, **env):
        env = {"IMAGE_ID": self.ID, "IMAGE_TURN_FILE": self.turn_file(name), "IMAGE_TURN_MAX": "600", **env}
        return self.end(self.job(name, "--look", **env), rc=rc)

    def turn_file(self, name):
        return os.path.join(self.root, name, "turn")

    def test_the_turn_covers_the_download_and_ends_with_the_load(self):
        self.look("a")
        self.assertEqual(self.turns(), [self.LOCK], "the job downloads without the turn")
        # Another job of the daemon waits, and after the bound goes on alone.
        self.assertIn("no turn at", self.look("b", IMAGE_LOCK_WAIT="0"))
        self.assertFalse(os.path.exists(self.turn_file("b")))
        # The job that has the turn does not wait for itself, and ends it.
        said = self.end(self.job("a", IMAGE_ID=self.ID, IMAGE_TAR=self.tar, IMAGE_TURN_FILE=self.turn_file("a"),
                                 IMAGE_LOCK_WAIT="0"))
        self.assertNotIn("no turn at", said)
        self.wait_event("removed " + self.LOCK)

    def test_a_waiting_look_finds_what_the_other_job_loaded(self):
        self.look("a")
        self.wait_event("made " + self.LOCK)
        second = self.job("b", "--look", IMAGE_ID=self.ID, IMAGE_TURN_FILE=self.turn_file("b"))
        self.wait_event("refused " + self.LOCK)
        self.end(self.job("a", IMAGE_ID=self.ID, IMAGE_TAR=self.tar, IMAGE_TURN_FILE=self.turn_file("a")))
        self.end(second)
        self.assertEqual((self.loads(), self.turns()), (1, []))
        self.assertFalse(os.path.exists(self.turn_file("b")))

    def test_the_turn_ends_when_the_download_did_not_arrive(self):
        self.look("a")
        said = self.end(self.job("a", IMAGE_ID=self.ID, IMAGE_TURN_FILE=self.turn_file("a")), rc=1)
        self.assertIn("download did not arrive", said)
        self.wait_event("removed " + self.LOCK)

    def test_a_turn_nobody_ends_is_bounded(self):
        self.look("a", IMAGE_TURN_MAX="1")
        self.wait_event("removed " + self.LOCK)

    def test_look_keeps_no_turn_it_has_no_use_for(self):
        # Without a place for the fifo the job downloads on its own.
        self.look("a", IMAGE_TURN_FILE="/nonexistent/turn")
        self.assertEqual(self.turns(), [])
        self.end(self.job("a", IMAGE_ID=self.ID, IMAGE_TAR=self.tar))
        self.look("a", rc=0)
        self.assertFalse(os.path.exists(self.turn_file("a")))
        self.assertEqual(self.turns(), [])


if __name__ == "__main__":
    unittest.main()
