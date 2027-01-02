# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for scripts/in-toolchain-image.sh (make scripts-test).

The wrapper runs every CI stage in a sibling container. Each case writes a stub
`docker` first on PATH that records every argv and runs the real script in an
empty directory with an environment built from scratch. A bad setting is
refused with exit 2 before docker is called, but for the one `docker info` that
comes before the memory bound is read; the CPU bound is capped at the daemon's
NCPU; the memory bound and the uid reach `docker create`; the
cache volumes follow CI_CACHE, CI_CACHE_CLASS and the network; the container
is removed on exit and the script exits with the command's status. No Docker
daemon.

IN_IMAGE_TEST_SCRIPT names another copy of the script to run instead (a
scratch mutation run); it is never set in the gate.
"""

import json
import os
import posixpath
import subprocess
import sys
import tarfile
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.environ.get("IN_IMAGE_TEST_SCRIPT") or os.path.join(HERE, "in-toolchain-image.sh")
PREFIX = "t-ci-"

# The stub docker: it appends each argv, as one JSON line, to STUB_RECORD.
# `info` prints STUB_NCPU (fails when it is `fail`), `cp` drains stdin
# (saving each tar to STUB_CP_SAVE when set) and
# `start` exits STUB_RC.
STUB = r'''
import json, os, sys

args = sys.argv[1:]
with open(os.environ["STUB_RECORD"], "a") as f:
    f.write(json.dumps(args) + "\n")
cmd = args[0] if args else ""
if cmd == "info":
    ncpu = os.environ.get("STUB_NCPU", "")
    if ncpu == "fail":
        sys.exit(1)
    print(ncpu)
elif cmd == "cp":
    data = sys.stdin.buffer.read()
    save = os.environ.get("STUB_CP_SAVE")
    if save and args[-2] == "-":
        n = len([x for x in os.listdir(save)])
        with open(os.path.join(save, f"cp{n}.tar"), "wb") as f:
            f.write(data)
elif cmd == "start":
    sys.exit(int(os.environ.get("STUB_RC") or 0))
'''


# The one docker call the script makes before it has read every setting: the
# daemon's CPU count.
INFO = ["info", "--format", "{{.NCPU}}"]


def flag_values(argv, flag):
    return [argv[i + 1] for i, a in enumerate(argv[:-1]) if a == flag]


class TestInToolchainImage(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name
        self.bin = os.path.join(self.dir, "bin")
        os.mkdir(self.bin)
        stub = os.path.join(self.bin, "docker")
        with open(stub, "w") as f:
            f.write(f"#!{sys.executable} -I\n" + STUB)
        os.chmod(stub, 0o755)
        self.work = os.path.join(self.dir, "work")
        os.mkdir(self.work)
        self.record = os.path.join(self.dir, "record")

    def tearDown(self):
        self.tmp.cleanup()

    def run_script(self, *args, **env):
        if os.path.exists(self.record):
            os.remove(self.record)
        full = {
            "PATH": self.bin + ":/usr/bin:/bin",
            "STUB_RECORD": self.record,
            "CI_STACK_PREFIX": PREFIX,
            "IN_IMAGE_CPUS": "2",
            "IN_IMAGE_MEMORY": "8g",
            "CI_CACHE": "off",
        }
        full.update(env)
        if not args:
            args = ("img:tag", "make", "x")
        p = subprocess.run(
            ["bash", SCRIPT, *args], cwd=self.work, env=full, capture_output=True, text=True
        )
        calls = []
        if os.path.exists(self.record):
            with open(self.record) as f:
                calls = [json.loads(line) for line in f]
        return p, calls

    def only(self, calls, cmd):
        found = [c for c in calls if c and c[0] == cmd]
        self.assertEqual(len(found), 1, f"one `docker {cmd}` expected: {calls}")
        return found[0]

    def test_one_argument_is_usage(self):
        p, calls = self.run_script("img:tag")
        self.assertEqual(p.returncode, 2)
        self.assertIn("usage:", p.stderr)
        self.assertEqual(calls, [])

    def test_bad_settings_refused_before_create(self):
        # Each with the docker calls made before the refusal.
        cases = [
            ("IN_IMAGE_NETWORK", "host", []),
            ("IN_IMAGE_UID", "0", []),
            ("IN_IMAGE_UID", "abc", []),
            ("CI_CACHE", "maybe", []),
            ("CI_CACHE_CLASS", "dev", []),
            ("IN_IMAGE_CACHE", "rel:/c", []),
            ("IN_IMAGE_CACHE_SAVE", "2", []),
            ("IN_IMAGE_CPUS", "0", []),
            ("IN_IMAGE_CPUS", "08", []),
            ("IN_IMAGE_CPUS", "1000000", []),
            ("IN_IMAGE_CPUS_MAX", "0", []),
            ("IN_IMAGE_CPUS_MAX", "x", []),
            ("CI_CGROUP_PARENT", "../x", []),
            ("CI_CGROUP_PARENT", "-x", []),
            ("CI_CGROUP_PARENT", "a//b", []),
            ("IN_IMAGE_MEMORY", "16G", [INFO]),
            ("IN_IMAGE_MEMORY", "0", [INFO]),
        ]
        for var, value, before in cases:
            with self.subTest(var=var, value=value):
                p, calls = self.run_script(**{var: value})
                self.assertEqual(p.returncode, 2, p.stderr)
                self.assertIn(var, p.stderr)
                self.assertEqual(calls, before)

    def test_image_cache_restored_under_its_name_into_the_parent(self):
        cache = os.path.join(self.dir, "cache")
        os.makedirs(os.path.join(cache, "build"))
        with open(os.path.join(cache, "build", "f"), "w") as f:
            f.write("x")
        # A relative symlink, as in the OP-TEE kernel tree (syscall.tbl):
        # its target must come through as is, not renamed like a member.
        os.makedirs(os.path.join(cache, "build", "sub"))
        os.symlink("../f", os.path.join(cache, "build", "sub", "link"))
        # A hardlink: tar stores it as a link to the first member's name,
        # so its target must be renamed with the members.
        os.link(os.path.join(cache, "build", "f"), os.path.join(cache, "build", "sub", "hard"))
        save = os.path.join(self.dir, "cp")
        os.mkdir(save)
        p, calls = self.run_script(IN_IMAGE_CACHE=f"{cache}:/var/tmp/tfm-work", STUB_CP_SAVE=save)
        self.assertEqual(p.returncode, 0, p.stderr)
        cps = [c for c in calls if c and c[0] == "cp" and c[-2] == "-"]
        self.assertTrue(cps[-1][-1].endswith(":/var/tmp"), cps)
        last = os.path.join(save, f"cp{len(cps) - 1}.tar")
        with tarfile.open(last) as tf:
            names = tf.getnames()
            members = tf.getmembers()
            link = tf.getmember("tfm-work/build/sub/link")
        self.assertIn("tfm-work/build/f", names)
        self.assertFalse([n for n in names if not n.startswith("tfm-work")], names)
        self.assertTrue(link.issym(), link)
        self.assertEqual(link.linkname, "../f")
        target = posixpath.normpath(posixpath.join(posixpath.dirname(link.name), link.linkname))
        self.assertIn(target, names)
        hards = [m for m in members if m.islnk()]
        self.assertEqual(len(hards), 1, hards)
        self.assertTrue(hards[0].linkname.startswith("tfm-work/build/"), hards[0])
        self.assertIn(hards[0].linkname, names)
        out = os.path.join(self.dir, "out")
        os.mkdir(out)
        with tarfile.open(last) as tf:
            tf.extractall(out, filter="tar")
        a = os.stat(os.path.join(out, "tfm-work", "build", "f"))
        b = os.stat(os.path.join(out, "tfm-work", "build", "sub", "hard"))
        self.assertEqual((a.st_dev, a.st_ino), (b.st_dev, b.st_ino))
        self.assertEqual(a.st_nlink, 2)

    def assert_cache_refused(self, ctr):
        cache = os.path.join(self.dir, "cache")
        os.makedirs(cache, exist_ok=True)
        p, calls = self.run_script(IN_IMAGE_CACHE=f"{cache}:{ctr}")
        self.assertEqual(p.returncode, 2, p.stderr)
        self.assertIn("IN_IMAGE_CACHE", p.stderr)
        self.assertEqual(len(p.stderr.strip().splitlines()), 1, p.stderr)
        self.assertEqual(calls, [])

    def test_image_cache_top_level_container_dir_refused(self):
        # Its parent is empty: nowhere to send the tree under its name.
        for ctr in ("/", "/work"):
            with self.subTest(ctr=ctr):
                self.assert_cache_refused(ctr)

    def test_image_cache_trailing_slash_container_dir_refused(self):
        # Its name is empty: the tree would go in under no name.
        self.assert_cache_refused("/var/tmp/tfm-work/")

    def test_cpus_capped_at_daemon(self):
        p, calls = self.run_script(IN_IMAGE_CPUS="64", STUB_NCPU="4")
        self.assertEqual(p.returncode, 0, p.stderr)
        create = self.only(calls, "create")
        self.assertEqual(flag_values(create, "--cpus"), ["4"])
        env = flag_values(create, "--env")
        self.assertIn("GOMAXPROCS=4", env)
        self.assertIn("GOFLAGS=-p=4", env)

    def test_cpus_below_daemon_or_daemon_unknown_unchanged(self):
        for ncpu in ("4", "fail"):
            with self.subTest(ncpu=ncpu):
                p, calls = self.run_script(IN_IMAGE_CPUS="2", STUB_NCPU=ncpu)
                self.assertEqual(p.returncode, 0, p.stderr)
                create = self.only(calls, "create")
                self.assertEqual(flag_values(create, "--cpus"), ["2"])
                self.assertIn("GOMAXPROCS=2", flag_values(create, "--env"))

    def test_cpus_capped_at_the_maximum(self):
        for env, want in (
            ({"IN_IMAGE_CPUS": "32"}, "8"),
            ({"IN_IMAGE_CPUS": "4"}, "4"),
            ({"IN_IMAGE_CPUS": "64", "IN_IMAGE_CPUS_MAX": "16"}, "16"),
        ):
            with self.subTest(env=env):
                p, calls = self.run_script(STUB_NCPU="64", **env)
                self.assertEqual(p.returncode, 0, p.stderr)
                create = self.only(calls, "create")
                self.assertEqual(flag_values(create, "--cpus"), [want])
                stage_env = flag_values(create, "--env")
                self.assertIn(f"GOMAXPROCS={want}", stage_env)
                self.assertIn(f"GOFLAGS=-p={want}", stage_env)

    def test_cgroup_parent(self):
        for env, want in (
            ({}, ["ci.slice"]),
            ({"CI_CGROUP_PARENT": "/ci/builds"}, ["/ci/builds"]),
            ({"CI_CGROUP_PARENT": ""}, []),
        ):
            with self.subTest(env=env):
                p, calls = self.run_script(**env)
                self.assertEqual(p.returncode, 0, p.stderr)
                create = self.only(calls, "create")
                self.assertEqual(flag_values(create, "--cgroup-parent"), want)

    def test_memory_bound_and_uid(self):
        p, calls = self.run_script(IN_IMAGE_MEMORY="16g", IN_IMAGE_UID="4242")
        self.assertEqual(p.returncode, 0, p.stderr)
        create = self.only(calls, "create")
        self.assertEqual(flag_values(create, "--memory"), ["16g"])
        self.assertEqual(flag_values(create, "--memory-swap"), ["16g"])
        self.assertEqual(flag_values(create, "--user"), ["4242:4242"])
        self.assertEqual(flag_values(create, "--network"), ["none"])

    def test_exit_status_and_container_removed(self):
        p, calls = self.run_script(STUB_RC="3")
        self.assertEqual(p.returncode, 3, p.stderr)
        create = self.only(calls, "create")
        name = flag_values(create, "--name")
        self.assertEqual(len(name), 1)
        self.assertTrue(name[0].startswith(PREFIX + "tc-"), name)
        self.assertIn(["rm", "-f", "-v", name[0]], calls)
        self.assertLess(calls.index(create), calls.index(["rm", "-f", "-v", name[0]]))

    def test_cache_on_network_none(self):
        p, calls = self.run_script(CI_CACHE="on")
        self.assertEqual(p.returncode, 0, p.stderr)
        run = self.only(calls, "run")
        create = self.only(calls, "create")
        self.assertLess(calls.index(run), calls.index(create))
        vols = flag_values(run, "-v")
        for kind in ("gobuild", "golangci", "gomod"):
            self.assertIn(f"{PREFIX}cache-pr-{kind}:/c/{kind}", vols)
        cvols = flag_values(create, "-v")
        self.assertIn(f"{PREFIX}cache-pr-gobuild:/cache/gobuild", cvols)
        self.assertIn(f"{PREFIX}cache-pr-golangci:/cache/golangci", cvols)
        self.assertIn("GOCACHE=/cache/gobuild", flag_values(create, "--env"))
        self.assertFalse([a for a in create if "cache-pr-gomod" in a], create)
        self.assertFalse([a for a in create if a.startswith("GOMODCACHE=")], create)

    def test_cache_on_bridge_main_mounts_gomod(self):
        p, calls = self.run_script(CI_CACHE="on", IN_IMAGE_NETWORK="bridge", CI_CACHE_CLASS="main")
        self.assertEqual(p.returncode, 0, p.stderr)
        create = self.only(calls, "create")
        self.assertIn(f"{PREFIX}cache-main-gomod:/cache/gomod", flag_values(create, "-v"))
        self.assertIn("GOMODCACHE=/cache/gomod", flag_values(create, "--env"))
        self.assertEqual(flag_values(create, "--network"), ["bridge"])

    def seed_script(self, klass):
        """The seed half of the volume-prep `docker run`'s sh -c script."""
        p, calls = self.run_script(CI_CACHE="on", CI_CACHE_CLASS=klass)
        self.assertEqual(p.returncode, 0, p.stderr)
        run = self.only(calls, "run")
        return run[-1].split("for d in /c/*")[0]

    def run_seed(self, seed, c_kib, m_kib, c_files=("old",), main_dirs=("gobuild", "golangci", "gomod")):
        """Runs the seed against a scratch /c and /m with a `du` that reports
        c_kib for the class volume and m_kib for main's; returns the kinds
        main's file reached."""
        root = os.path.join(self.dir, "vols")
        for k in ("gobuild", "golangci", "gomod"):
            os.makedirs(os.path.join(root, "c", k))
            for f in c_files:
                with open(os.path.join(root, "c", k, f), "w") as fh:
                    fh.write("x")
        for k in main_dirs:
            os.makedirs(os.path.join(root, "m", k))
            with open(os.path.join(root, "m", k, "main-file"), "w") as fh:
                fh.write("m")
        dubin = os.path.join(self.dir, "dubin")
        os.makedirs(dubin, exist_ok=True)
        du = os.path.join(dubin, "du")
        with open(du, "w") as fh:
            fh.write('#!/bin/sh\ncase "$2" in "$DU_CROOT"/*) s=$DU_C ;; *) s=$DU_M ;; esac\nprintf \'%s\\t%s\\n\' "$s" "$2"\n')
        os.chmod(du, 0o755)
        script = seed.replace("/c/", root + "/c/").replace("/m/", root + "/m/")
        env = {"PATH": dubin + ":/usr/bin:/bin", "DU_CROOT": root + "/c", "DU_C": str(c_kib), "DU_M": str(m_kib)}
        p = subprocess.run(["sh", "-c", script], env=env, capture_output=True, text=True)
        self.assertEqual(p.returncode, 0, p.stderr)
        got = sorted(k for k in ("gobuild", "golangci", "gomod")
                     if os.path.exists(os.path.join(root, "c", k, "main-file")))
        for k in ("gobuild", "golangci", "gomod"):
            for f in c_files:
                self.assertTrue(os.path.exists(os.path.join(root, "c", k, f)), "the seed never removes what the volume holds")
        subprocess.run(["rm", "-rf", root], check=True)
        return got

    def test_seed_v8_nearly_empty_volume_seeded_from_main(self):
        # ci-template v1.85.3 (3): under 512 MiB and under a quarter of main's.
        all3 = ["gobuild", "golangci", "gomod"]
        for klass in ("pr", "mq"):
            with self.subTest(klass=klass):
                seed = self.seed_script(klass)
                self.assertEqual(self.run_seed(seed, 0, 100, c_files=()), all3, "an empty volume is seeded")
                self.assertEqual(self.run_seed(seed, 4, 4, c_files=()), all3, "an empty volume is seeded whatever main's size")
                self.assertEqual(self.run_seed(seed, 1000, 4001), all3, "a nearly empty volume is seeded")
                self.assertEqual(self.run_seed(seed, 1000, 4000), [], "a quarter of main's is not nearly empty")
                self.assertEqual(self.run_seed(seed, 524288, 10 * 524288), [], "512 MiB is not nearly empty")
                self.assertEqual(self.run_seed(seed, 524287, 10 * 524288), all3, "just under 512 MiB is")
                self.assertEqual(self.run_seed(seed, 0, 100, c_files=(), main_dirs=("gomod",)), ["gomod"],
                                 "a kind main has no volume for is left alone")

    def test_seed_main_class_never_seeds(self):
        p, calls = self.run_script(CI_CACHE="on", CI_CACHE_CLASS="main")
        self.assertEqual(p.returncode, 0, p.stderr)
        run = self.only(calls, "run")
        self.assertFalse([v for v in flag_values(run, "-v") if ":/m/" in v], run)
        self.assertTrue(run[-1].startswith("for d in /c/*"), run[-1])

    def test_seed_expands_in_the_container_not_on_the_host(self):
        # The seed is built double-quoted with escaped `$`: every expansion
        # reaches the container's sh as text, none is made by the host's bash.
        seed = self.seed_script("pr")
        for text in ("/m/$k ]", "$(du -sk /c/$k", "$(ls -A /c/$k", "$((${c:-0} * 4))", '"${m:-0}"', "cp -a /m/$k/. /c/$k/"):
            self.assertIn(text, seed)

    def test_seed_carries_no_lint_suppression(self):
        # Project rule: a lint suppression is never added to pass a gate.
        with open(SCRIPT) as f:
            text = f.read()
        block = text[text.index("  seed=\n"):text.index("  margs=()")]
        self.assertIn("seed+=", block)
        self.assertNotIn("shellcheck", block)

    def test_cache_off_bridge_modcache_in_var_tmp(self):
        p, calls = self.run_script(IN_IMAGE_NETWORK="bridge")
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertFalse([c for c in calls if c[0] == "run"], calls)
        create = self.only(calls, "create")
        env = flag_values(create, "--env")
        self.assertIn("GOMODCACHE=/var/tmp/gomodcache", env)
        self.assertIn("GOCACHE=/var/tmp/gocache", env)
        self.assertFalse(flag_values(create, "-v"), create)


if __name__ == "__main__":
    unittest.main()
