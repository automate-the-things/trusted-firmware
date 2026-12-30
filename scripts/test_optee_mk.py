# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Tests for mk/optee.mk's make logic (make scripts-test).

Through the make targets themselves, without fetching or building: the pin is
a release tag and the commit it must resolve to, the cache is outside the
checkout, and each refusal of `make optee-run` and `make optee-tools` comes
before anything is fetched, built or written. Every cache a test names is a
fresh temporary directory, removed by the test; the shared upstream cache is
never touched."""

import os
import re
import shutil
import subprocess
import tempfile
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

PRINT = "tfw-print-%: ; @echo $($*)"


def make(*args, env=None):
    """Run make in the repository, quietly; return (rc, stdout + stderr)."""
    p = subprocess.run(
        ["make", "-s", "--no-print-directory", *args],
        cwd=REPO, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        env=env, check=False)
    return p.returncode, p.stdout


def var(name, *args, env=None):
    rc, out = make("--eval", PRINT, "tfw-print-" + name, *args, env=env)
    if rc != 0:
        raise AssertionError(f"make print {name}: {out}")
    return out.strip()


class OpteePin(unittest.TestCase):

    def test_the_pin_is_one_release_tag_and_the_commit_it_resolves_to(self):
        self.assertRegex(var("OPTEE_RELEASE"), r"^\d+\.\d+\.\d+$")
        self.assertRegex(var("OPTEE_MANIFEST_COMMIT"), r"^[0-9a-f]{40}$")
        self.assertEqual(var("OPTEE_MANIFEST_FILE"), "qemu_v8.xml")
        self.assertRegex(var("OPTEE_REPO_TAG"), r"^v\d+\.\d+$")
        self.assertRegex(var("OPTEE_REPO_COMMIT"), r"^[0-9a-f]{40}$")
        self.assertRegex(var("OPTEE_GP_CORE_API"), r"^\d+\.\d+\.\d+$")

    def test_the_fetch_asks_for_the_tag_and_checks_both_commits(self):
        with tempfile.TemporaryDirectory() as tmp:
            cache = os.path.join(tmp, "cache")
            release = var("OPTEE_RELEASE")
            stamp = os.path.join(cache, release, ".tfw-synced")
            rc, out = make("-n", "OPTEE_CACHE=" + cache, stamp)
            self.assertEqual(rc, 0, out)
            self.assertIn("-b refs/tags/" + release + " -m qemu_v8.xml", out)
            self.assertIn("--branch " + var("OPTEE_REPO_TAG"), out)
            self.assertIn(var("OPTEE_MANIFEST_COMMIT"), out)
            self.assertIn(var("OPTEE_REPO_COMMIT"), out)
            self.assertNotRegex(out, r"-b (master|main)\b")
            self.assertFalse(os.path.exists(cache), "make -n wrote the cache")


class OpteeCache(unittest.TestCase):

    def test_the_default_cache_is_under_home_and_outside_the_checkout(self):
        with tempfile.TemporaryDirectory() as home:
            env = dict(os.environ, HOME=home)
            cache = var("OPTEE_CACHE", env=env)
            self.assertTrue(cache.startswith(home + os.sep), cache)
            self.assertFalse(os.path.abspath(cache).startswith(REPO + os.sep), cache)

    def test_a_cache_inside_the_checkout_is_refused_before_anything_is_made(self):
        for name in ("optee-tools", "optee-qemu", "optee-qemu-unpack", "optee-run", "integration-test-optee"):
            with self.subTest(target=name):
                inside = tempfile.mkdtemp(prefix="optee-cache-", dir=os.path.join(REPO, "build"))
                os.rmdir(inside)
                try:
                    for cache in (inside, os.path.relpath(inside, REPO)):
                        rc, out = make(name, "OPTEE_CACHE=" + cache, "OPTEE_GUEST_CMD=true")
                        self.assertNotEqual(rc, 0, out)
                        self.assertIn("is inside the checkout", out)
                        self.assertFalse(os.path.exists(inside), "the refused cache was created")
                finally:
                    shutil.rmtree(inside, ignore_errors=True)


class OpteeRunRefusals(unittest.TestCase):

    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp)
        self.cache = os.path.join(self.tmp, "cache")

    def refused(self, *args):
        rc, out = make("optee-run", "OPTEE_CACHE=" + self.cache, *args)
        self.assertNotEqual(rc, 0, out)
        self.assertFalse(os.path.exists(self.cache), "a refused run wrote the cache")
        return out

    def test_a_missing_share_directory_is_refused(self):
        missing = os.path.join(self.tmp, "no-such-share")
        out = self.refused("OPTEE_SHARE=" + missing, "OPTEE_GUEST_CMD=true")
        self.assertIn(missing + " is not a directory", out)
        self.assertFalse(os.path.exists(missing))

    def test_a_share_qemu_cannot_mount_is_refused(self):
        share = os.path.join(self.tmp, "a,b")
        os.mkdir(share)
        out = self.refused("OPTEE_SHARE=" + share, "OPTEE_GUEST_CMD=true")
        self.assertIn("has a comma or a space", out)

    def test_no_guest_command_is_refused(self):
        out = self.refused("OPTEE_SHARE=" + self.tmp)
        self.assertIn("OPTEE_GUEST_CMD names nothing to run", out)

    def test_the_guest_command_reaches_the_recipe_as_written(self):
        cmd = """xtest -t regression "1001 1002" 'a b' $HOME"""
        rc, out = make("--eval", 'tfw-env: ; @printf "%s\\n" "$$OPTEE_GUEST_CMD"', "tfw-env",
                       "OPTEE_GUEST_CMD=" + cmd)
        self.assertEqual(rc, 0, out)
        self.assertEqual(out, cmd + "\n")
        rc, out = make("-n", "optee-run", "OPTEE_CACHE=" + self.cache, "OPTEE_GUEST_CMD=" + cmd)
        self.assertEqual(rc, 0, out)
        self.assertIn('--cmd "$OPTEE_GUEST_CMD"', out)
        self.assertFalse(os.path.exists(self.cache))


class OpteeTa(unittest.TestCase):
    """The TA's UUID is one literal everywhere it is a file name, and the build
    puts the TA and tfw-ta-check in the guest through a second overlay."""

    UUID = "23751b49-3a76-4e49-b63c-e5853742fa1f"

    def read(self, *path):
        with open(os.path.join(REPO, *path), encoding="utf-8") as f:
            return f.read()

    def test_the_uuid_is_the_literal_in_the_make_the_ta_and_its_header(self):
        self.assertEqual(var("OPTEE_TA_UUID"), self.UUID)
        self.assertIn("BINARY = " + self.UUID + "\n", self.read("optee", "ta", "Makefile"))
        hexes = self.UUID.replace("-", "")
        fields = [hexes[0:8], hexes[8:12], hexes[12:16]]
        node = ",".join("0x%su" % hexes[i:i + 2] for i in range(16, 32, 2))
        want = "{%s,{%s}}" % (",".join("0x%su" % f for f in fields), node)
        header = self.read("optee", "ta", "include", "tfw_ta.h")
        m = re.search(r"#define TFW_TA_UUID((?:[^\n]*\\\n)*[^\n]*)", header)
        self.assertIsNotNone(m, "tfw_ta.h defines no TFW_TA_UUID")
        self.assertEqual(re.sub(r"[\s\\]", "", m.group(1)), want)

    def test_upstreams_overlay_comes_first_and_the_tas_second(self):
        with tempfile.TemporaryDirectory() as tmp:
            cache = os.path.join(tmp, "cache")
            flags = var("OPTEE_BUILD_FLAGS", "OPTEE_CACHE=" + cache)
            root = os.path.join(cache, var("OPTEE_RELEASE"))
            # The recipe's echo reads the shell quotes that keep it one argument.
            self.assertIn("BR2_ROOTFS_OVERLAY=" + root + "/build/br-ext/board/qemu/overlay "
                          + root + "/tfw/overlay", flags)
            self.assertFalse(os.path.exists(cache))

    def test_the_ta_and_the_check_are_built_between_two_passes_and_installed(self):
        with tempfile.TemporaryDirectory() as tmp:
            cache = os.path.join(tmp, "cache")
            root = os.path.join(cache, var("OPTEE_RELEASE"))
            rc, out = make("-n", "--assume-old=optee-tools", "OPTEE_CACHE=" + cache, "optee-qemu")
            self.assertEqual(rc, 0, out)
            ta = out.index("-C " + REPO + "/optee/ta ")
            check = out.index("-C " + REPO + "/optee/check ")
            self.assertLess(out.index(" all"), ta)
            self.assertLess(ta, check)
            self.assertIn(" all", out[check:])
            self.assertIn(root + "/tfw/overlay/lib/optee_armtz/" + self.UUID + ".ta", out)
            self.assertIn(root + "/tfw/overlay/usr/bin/tfw-ta-check", out)
            self.assertFalse(os.path.exists(cache), "make -n wrote the cache")

    def test_the_integration_test_runs_xtest_then_the_check_and_reads_both_commands(self):
        mk = self.read("mk", "optee.mk")
        self.assertIn("$(call optee-it-boot,xtest -l 0 && tfw-ta-check,$(OPTEE_IT_LOG))", mk)
        self.assertIn("OPTEE_GUEST_CMD='$(1)'", mk)
        _, out = self.recipe("integration-test-optee")
        self.assertIn("OPTEE_GUEST_CMD='xtest -l 0 && tfw-ta-check'", out)
        self.assertIn("test cases? of which 0 failed", out)
        self.assertIn("'tfw-ta-check: vault PASS, 12 of 12 passed'", out)
        for line in ("tfw-ta-check: ok get-info", "tfw-ta-check: ok get-random",
                     "tfw-ta-check: ok seal-max", "tfw-ta-check: ok seal-over",
                     "tfw-ta-check: ok unseal-over",
                     "tfw-ta-check: PASS, 21 of 21 passed"):
            self.assertIn("'" + line + "'", mk)

    # The vault TA (#1389, docs/plans/1389.md item 4).
    VAULT_UUID = "5d6a0cd6-896f-4bf2-853c-320dfd1fd741"
    VAULT_LINES = (
        "tfw-ta-check: ok vault-get-info", "tfw-ta-check: ok vault-store-fetch",
        "tfw-ta-check: ok vault-wipe", "tfw-ta-check: ok vault-fetch-wiped",
        "tfw-ta-check: ok vault-handle-fresh", "tfw-ta-check: ok vault-store-over",
        "tfw-ta-check: ok vault-fetch-short", "tfw-ta-check: ok vault-bad-types",
        "tfw-ta-check: ok vault-unknown-id", "tfw-ta-check: ok vault-maint-refused",
        "tfw-ta-check: ok vault-kept-alive", "tfw-ta-check: ok vault-public-refused",
    )

    def build(self, *args):
        """optee-qemu's recipe, as make -n prints it, with the cache in a temporary directory."""
        with tempfile.TemporaryDirectory() as tmp:
            cache = os.path.join(tmp, "cache")
            root = os.path.join(cache, var("OPTEE_RELEASE"))
            rc, out = make("-n", "--assume-old=optee-tools", "OPTEE_CACHE=" + cache,
                           *args, "optee-qemu")
            self.assertEqual(rc, 0, out)
            self.assertFalse(os.path.exists(cache), "make -n wrote the cache")
            return root, out

    def test_the_vault_uuid_is_the_literal_in_the_make_the_ta_and_its_header(self):
        self.assertEqual(var("OPTEE_VAULT_UUID"), self.VAULT_UUID)
        self.assertIn("BINARY = " + self.VAULT_UUID + "\n", self.read("optee", "vault", "Makefile"))
        hexes = self.VAULT_UUID.replace("-", "")
        fields = [hexes[0:8], hexes[8:12], hexes[12:16]]
        node = ",".join("0x%su" % hexes[i:i + 2] for i in range(16, 32, 2))
        want = "{%s,{%s}}" % (",".join("0x%su" % f for f in fields), node)
        header = self.read("optee", "ta", "include", "tfw_vault_ta.h")
        m = re.search(r"#define TFW_VAULT_TA_UUID((?:[^\n]*\\\n)*[^\n]*)", header)
        self.assertIsNotNone(m, "tfw_vault_ta.h defines no TFW_VAULT_TA_UUID")
        self.assertEqual(re.sub(r"[\s\\]", "", m.group(1)), want)

    def test_the_vault_is_one_instance_kept_alive_for_every_session(self):
        flags = re.findall(r"^#define TA_FLAGS\s+\(([^)]*)\)$",
                           self.read("optee", "vault", "user_ta_header_defines.h"), re.M)
        self.assertEqual([sorted(f.split(" | ")) for f in flags],
                         [["TA_FLAG_INSTANCE_KEEP_ALIVE", "TA_FLAG_MULTI_SESSION",
                           "TA_FLAG_SINGLE_INSTANCE"]])

    def test_the_vault_ta_is_built_between_the_two_passes_and_installed(self):
        root, out = self.build()
        ta = out.index("-C " + REPO + "/optee/ta ")
        vault = out.index("-C " + REPO + "/optee/vault ")
        check = out.index("-C " + REPO + "/optee/check ")
        self.assertLess(out.index(" all"), vault)
        self.assertLess(ta, vault)
        self.assertLess(vault, check)
        self.assertIn(" all", out[check:])
        self.assertIn("O=" + root + "/tfw/vault", out)
        self.assertIn(root + "/tfw/vault/" + self.VAULT_UUID + ".ta", out)
        self.assertIn(root + "/tfw/overlay/lib/optee_armtz/" + self.VAULT_UUID + ".ta", out)
        # A cache built before the vault TA has another marker, so it rebuilds.
        self.assertEqual(os.path.basename(var("OPTEE_BUILT")), ".tfw-built-vault")

    def test_each_ta_gets_its_sbom_from_its_own_link(self):
        root, out = self.build()
        sboms = re.findall(r"scripts/sbom_firmware\.py .*?mv -fT \S+ \"(\S+)\"", out, re.S)
        self.assertEqual(sboms, [os.path.join(root, "tfw", d, uuid + ".cdx.json") for d, uuid in
                                 (("ta", var("OPTEE_TA_UUID")), ("vault", self.VAULT_UUID))])
        for sbom in sboms:
            stem = sbom[:-len(".cdx.json")]
            made = out.index("O=" + os.path.dirname(sbom))
            self.assertLess(made, out.index('--map "%s.map"' % stem))
            self.assertLess(out.index('--map "%s.map"' % stem), out.index("install -D"))
        self.assertEqual(out.count("""--cc "${cc}gcc" --build optee --own 'tfw_*.o'"""), 2)
        # What fails in it stops the recipe: no shell drops its status.
        self.assertNotRegex(out, r"\.cdx\.json\"\s*\)\s*(\|\||&&)")

    def test_the_vault_heap_size_reaches_the_ta_build(self):
        self.assertEqual(var("OPTEE_VAULT_DATA_SIZE"), "65536")
        _, out = self.build("OPTEE_VAULT_DATA_SIZE=12288")
        vault = out[out.index("-C " + REPO + "/optee/vault "):]
        check = out[out.index("-C " + REPO + "/optee/check "):]
        self.assertIn("TFW_VAULT_DATA_SIZE=12288", vault.split("\n")[0])
        self.assertIn("TFW_VAULT_DATA_SIZE=12288", check.split("\n")[0])
        # Each make hands the value on as the define its sources read.
        self.assertIn("-DTFW_VAULT_DATA_SIZE=$(TFW_VAULT_DATA_SIZE)",
                      self.read("optee", "vault", "Makefile"))
        self.assertIn("-DTFW_VAULT_DATA_SIZE=$(TFW_VAULT_DATA_SIZE)u",
                      self.read("optee", "check", "Makefile"))
        self.assertIn("TA_DATA_SIZE   TFW_VAULT_DATA_SIZE",
                      self.read("optee", "vault", "user_ta_header_defines.h"))

    def test_the_maintenance_identity_reaches_the_vault_build_and_the_stamp_comes_last(self):
        maint = ("TFW_VAULT_MAINT_LOGIN=6", "TFW_VAULT_MAINT_UUID=1,2,3")
        root, out = self.build(*maint)
        vault = out[out.index("-C " + REPO + "/optee/vault "):].split("O=")[0]
        self.assertIn("TFW_VAULT_MAINT_LOGIN='6'", vault)
        self.assertIn("TFW_VAULT_MAINT_UUID='1,2,3'", vault)
        stamp = root + "/.tfw-prebuilt"
        self.assertLess(out.index("rm -f " + stamp), out.index("-C " + REPO + "/optee/vault "))
        self.assertTrue(out.rstrip().split("\n")[-2].endswith(
            "echo '%s' > %s" % (var("OPTEE_TFW_KEY", *maint), stamp)), out[-300:])

    def test_the_integration_test_requires_every_vault_line(self):
        mk = self.read("mk", "optee.mk")
        for line in self.VAULT_LINES:
            self.assertIn("'" + line + "'", mk)
        n = len(self.VAULT_LINES)
        self.assertIn("'tfw-ta-check: vault PASS, %d of %d passed'" % (n, n), mk)
        # The check's own case names are the required lines, one for one.
        names = re.findall(r'tfw_check_verdict\(&c, "(vault-[a-z-]+)"',
                           self.read("optee", "check", "vault.c"))
        self.assertEqual(["tfw-ta-check: ok " + x for x in names], list(self.VAULT_LINES))

    # The legs CI runs side by side (Tenant 04:53Z 12-10, owner ruling 1906).
    def recipe(self, target, *args):
        """target's recipe, as make -n prints it, with the cache in a temporary directory."""
        with tempfile.TemporaryDirectory() as tmp:
            cache = os.path.join(tmp, "cache")
            rc, out = make("-n", "OPTEE_CACHE=" + cache, *args, target)
            self.assertFalse(os.path.exists(cache), "make -n wrote the cache")
            return rc, out

    def guest_cmd(self, out):
        m = re.findall(r"OPTEE_GUEST_CMD='([^']*)'", out)
        self.assertEqual(len(m), 1, out)
        return m[0]

    def test_each_xtest_leg_runs_its_group_and_rest_runs_every_other_case(self):
        groups = var("OPTEE_XTEST_GROUPS").split()
        self.assertEqual(var("OPTEE_XTEST_LEGS").split(), groups + ["rest"])
        self.assertEqual(len(set(groups)), len(groups))
        for g in groups:
            with self.subTest(leg=g):
                rc, out = self.recipe("integration-test-optee-xtest", "OPTEE_XTEST_LEG=" + g)
                self.assertEqual(rc, 0, out)
                self.assertEqual(self.guest_cmd(out), "xtest -l 0 " + g)
                self.assertIn("test cases? of which 0 failed", out)
                self.assertIn("integration-test-xtest-%s.log" % g, out)
        rc, out = self.recipe("integration-test-optee-xtest", "OPTEE_XTEST_LEG=rest")
        self.assertEqual(rc, 0, out)
        # Only -x terms: xtest starts from every case and drops each group's.
        self.assertEqual(self.guest_cmd(out),
                         "xtest -l 0 " + " ".join("-x " + g for g in groups))
        self.assertIn("test cases? of which 0 failed", out)

    def test_no_group_names_another_groups_cases(self):
        # xtest matches a filter anywhere in the case ID: no group may hold another.
        groups = var("OPTEE_XTEST_GROUPS").split()
        for a in groups:
            for b in groups:
                if a != b:
                    self.assertNotIn(a, b)

    def test_an_unknown_or_missing_xtest_leg_is_refused(self):
        for args in (("OPTEE_XTEST_LEG=regression",), ("OPTEE_XTEST_LEG=bogus",), ()):
            with self.subTest(args=args):
                with tempfile.TemporaryDirectory() as tmp:
                    cache = os.path.join(tmp, "cache")
                    rc, out = make("integration-test-optee-xtest", "OPTEE_CACHE=" + cache, *args)
                    self.assertNotEqual(rc, 0, out)
                    self.assertIn("is none of", out)
                    self.assertFalse(os.path.exists(cache), "a refused leg wrote the cache")

    def test_the_tachk_leg_runs_the_check_alone_and_requires_every_line(self):
        rc, out = self.recipe("integration-test-optee-tachk")
        self.assertEqual(rc, 0, out)
        self.assertEqual(self.guest_cmd(out), "tfw-ta-check")
        self.assertNotIn("xtest", out.replace("integration-test-optee", ""))
        block = re.search(r"\nOPTEE_TACHK_LINES := (.*?[^\\])\n", self.read("mk", "optee.mk"), re.S)
        self.assertIsNotNone(block, "mk/optee.mk sets no OPTEE_TACHK_LINES")
        lines = re.findall(r"'(tfw-ta-check: [^']*)'", block.group(1))
        self.assertEqual(len(lines), 21)
        for line in lines:
            self.assertIn("'" + line + "'", out)
        _, whole = self.recipe("integration-test-optee")
        self.assertEqual(re.findall(r"'(tfw-ta-check: [^']*)'", whole), lines)

    def test_the_ci_matrix_runs_every_leg_and_the_check(self):
        with open(os.path.join(REPO, ".github", "workflows", "ci.yml"), encoding="utf-8") as f:
            ci = f.read()
        job = re.search(r"\n  optee:\n(.*?)\n  [a-z][a-z0-9-]*:\n", ci, re.S)
        self.assertIsNotNone(job, "ci.yml has no optee job")
        legs = re.findall(r"\n          - leg: (\S+)\n            targets: ([^\n]+)", job.group(1))
        self.assertEqual([l for l, _ in legs], var("OPTEE_XTEST_LEGS").split())
        targets = {l: t.split() for l, t in legs}
        for leg, t in targets.items():
            self.assertEqual(t[0], "integration-test-optee-xtest", leg)
        self.assertEqual(sum(t.count("integration-test-optee-tachk") for t in targets.values()), 1)
        self.assertIn("fail-fast: false", job.group(1))


class OpteeCheckBuild(unittest.TestCase):
    """optee/check rebuilds tfw-ta-check when its build command changes, not
    only when a source does: a warm O never keeps a checker of another heap."""

    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp)
        os.makedirs(os.path.join(self.tmp, "bin"))
        gcc = os.path.join(self.tmp, "bin", "gcc")
        with open(gcc, "w", encoding="utf-8") as f:
            f.write('#!/bin/sh\nout=\nfor a; do [ "$prev" = -o ] && out=$a; prev=$a; done\n'
                    'printf \'%s\\n\' "$*" > "$out"\n')
        os.chmod(gcc, 0o755)

    def build(self, size):
        out = os.path.join(self.tmp, "out")
        rc, log = make("-C", "optee/check", "CROSS_COMPILE=" + os.path.join(self.tmp, "bin") + "/",
                       "TFW_VAULT_DATA_SIZE=" + size, "SYSROOT=/x", "TEEC_EXPORT=/x/usr", "O=" + out)
        self.assertEqual(rc, 0, log)
        with open(os.path.join(out, "tfw-ta-check"), encoding="utf-8") as f:
            return f.read()

    def test_a_new_heap_size_alone_rebuilds_the_checker(self):
        self.assertIn("-DTFW_VAULT_DATA_SIZE=65536u", self.build("65536"))
        self.assertIn("-DTFW_VAULT_DATA_SIZE=4096u", self.build("4096"))
        os.remove(os.path.join(self.tmp, "bin", "gcc"))
        self.assertIn("-DTFW_VAULT_DATA_SIZE=4096u", self.build("4096"))


class OpteeJobs(unittest.TestCase):
    """The default job count is the smaller of the CPUs and one job per 2 GiB
    of the memory the build may use: the cgroup limit, else MemAvailable."""

    GIB = 1 << 30

    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp)
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("OPTEE_")}
        self.cpus = int(subprocess.run(["nproc"], stdout=subprocess.PIPE, text=True,
                                       check=True).stdout)

    def write(self, name, text):
        path = os.path.join(self.tmp, name)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
        return path

    def jobs(self, cgroup, meminfo="MemAvailable:   1073741824 kB\n", *args):
        return var("OPTEE_JOBS",
                   "OPTEE_CGROUP_MEM=" + self.write("memory.max", cgroup),
                   "OPTEE_MEMINFO=" + self.write("meminfo", meminfo),
                   *args, env=self.env)

    def test_a_cgroup_limit_caps_the_jobs(self):
        if self.cpus < 2:
            self.skipTest("fewer than 2 CPUs")
        self.assertEqual(self.jobs("%d\n" % (4 * self.GIB)), "2")

    def test_no_cgroup_limit_falls_back_to_meminfo(self):
        if self.cpus < 3:
            self.skipTest("fewer than 3 CPUs")
        meminfo = "MemTotal:       67108864 kB\nMemAvailable:    6291456 kB\n"
        self.assertEqual(self.jobs("max\n", meminfo), "3")

    def test_a_missing_cgroup_file_falls_back_to_meminfo(self):
        if self.cpus < 3:
            self.skipTest("fewer than 3 CPUs")
        meminfo = self.write("meminfo", "MemAvailable:    6291456 kB\n")
        out = var("OPTEE_JOBS", "OPTEE_CGROUP_MEM=" + os.path.join(self.tmp, "none"),
                  "OPTEE_MEMINFO=" + meminfo, env=self.env)
        self.assertEqual(out, "3")

    def test_too_little_memory_still_runs_one_job(self):
        self.assertEqual(self.jobs("%d\n" % self.GIB), "1")

    def test_the_jobs_never_exceed_the_cpus(self):
        self.assertEqual(self.jobs("%d\n" % (1024 * self.GIB)), str(self.cpus))

    def test_a_given_job_count_wins(self):
        self.assertEqual(self.jobs("%d\n" % self.GIB, "MemAvailable: 1 kB\n", "OPTEE_JOBS=5"), "5")

    def test_buildroot_gets_the_same_job_count(self):
        cache = os.path.join(self.tmp, "cache")
        rc, out = make("-n", "--assume-old=optee-tools", "OPTEE_CACHE=" + cache,
                       "OPTEE_JOBS=3", "optee-qemu", env=self.env)
        self.assertEqual(rc, 0, out)
        alls = [l for l in out.splitlines() if l.endswith(" all")]
        self.assertEqual(len(alls), 2, out)
        for line in alls:
            self.assertIn(" -j3 ", line)
            self.assertIn(" BR2_JLEVEL=3 ", line)
        self.assertFalse(os.path.exists(cache), "make -n wrote the cache")


class OpteePrebuilt(unittest.TestCase):
    """#1594: CI runs optee-qemu once a run; optee-qemu-pack hands its rebuilt
    root filesystem to the legs, which optee-qemu-unpack over their stack."""

    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp)
        self.release = var("OPTEE_RELEASE")

    def stack(self, name, rootfs, stamp=None, stack_key=None):
        """A stand-in restored stack: the built marker with its stack key (this tree's unless
        given), a root filesystem, the overlay and, given one, the stamp optee-qemu writes when
        it finishes."""
        cache = os.path.join(self.tmp, name)
        root = os.path.join(cache, self.release)
        if stack_key is None:
            stack_key = var("OPTEE_STACK_KEY")
        files = [(".tfw-built-vault", stack_key + "\n"), ("out-br/images/rootfs.cpio.gz", rootfs),
                 ("out/bin/rootfs.cpio.uboot", rootfs + " uboot"),
                 ("tfw/overlay/usr/bin/tfw-ta-check", rootfs + " check")]
        files += [("tfw/overlay/lib/optee_armtz/%s.ta" % var(u), rootfs + " " + u)
                  for u in ("OPTEE_TA_UUID", "OPTEE_VAULT_UUID")]
        if stamp is not None:
            files.append((".tfw-prebuilt", stamp + "\n"))
        for rel, text in files:
            path = os.path.join(root, rel)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w", encoding="utf-8") as f:
                f.write(text)
        return cache, root

    def built(self, name, rootfs, *args):
        """A stack optee-qemu built from this tree, with make args `args`."""
        return self.stack(name, rootfs, var("OPTEE_TFW_KEY", *args))

    def pack(self, cache, *args):
        p = subprocess.run(["make", "-s", "--no-print-directory", "optee-qemu-pack",
                            "OPTEE_CACHE=" + cache, *args],
                           cwd=REPO, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
        self.assertEqual(p.returncode, 0, p.stderr)
        tar = os.path.join(self.tmp, "optee-qemu.tar")
        with open(tar, "wb") as f:
            f.write(p.stdout)
        return tar

    def read(self, root, rel):
        with open(os.path.join(root, rel), encoding="utf-8") as f:
            return f.read()

    def refused(self, cache, root, tar, why, *args, cwd=REPO):
        """Unpack `tar` over the stack in `cache` from `cwd`; assert it is refused for `why`
        and the restored stack is as it was."""
        p = subprocess.run(["make", "-s", "--no-print-directory", *args, "optee-qemu-unpack",
                            "OPTEE_CACHE=" + cache, "OPTEE_PREBUILT=" + tar],
                           cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                           check=False)
        self.assertNotEqual(p.returncode, 0, p.stdout)
        self.assertIn(why, p.stdout)
        self.assertEqual(self.read(root, "out-br/images/rootfs.cpio.gz"), "the saving commit")
        self.assertEqual(self.read(root, "out/bin/rootfs.cpio.uboot"), "the saving commit uboot")
        self.assertEqual(self.read(root, "tfw/overlay/usr/bin/tfw-ta-check"), "the saving commit check")

    def test_unpack_puts_the_packed_build_over_a_restored_stack(self):
        built, _ = self.built("built", "this commit")
        tar = self.pack(built)
        cache, root = self.stack("leg", "the saving commit")
        rc, out = make("optee-qemu-unpack", "OPTEE_CACHE=" + cache, "OPTEE_PREBUILT=" + tar)
        self.assertEqual(rc, 0, out)
        self.assertEqual(self.read(root, "out-br/images/rootfs.cpio.gz"), "this commit")
        # The file the guest's U-Boot loads.
        self.assertEqual(self.read(root, "out/bin/rootfs.cpio.uboot"), "this commit uboot")
        self.assertEqual(self.read(root, "tfw/overlay/usr/bin/tfw-ta-check"), "this commit check")
        for u in ("OPTEE_TA_UUID", "OPTEE_VAULT_UUID"):
            self.assertEqual(self.read(root, "tfw/overlay/lib/optee_armtz/%s.ta" % var(u)), "this commit " + u)
        self.assertEqual(self.read(root, ".tfw-prebuilt").strip(), var("OPTEE_TFW_KEY"))
        self.assertEqual(self.read(root, ".tfw-built-vault").strip(), var("OPTEE_STACK_KEY"))
        self.assertEqual([n for n in os.listdir(root) if n.startswith(".tfw-unpack")], [])

    def test_unpack_refuses_a_stack_of_other_pins_or_unstamped(self):
        built, _ = self.built("built", "this commit")
        tar = self.pack(built)
        for name, key in (("other", var("OPTEE_STACK_KEY", "OPTEE_MANIFEST_COMMIT=0")), ("old", "")):
            cache, root = self.stack(name, "the saving commit", stack_key=key)
            self.refused(cache, root, tar, "not this tree's " + var("OPTEE_STACK_KEY"))

    def test_unpack_refuses_a_build_for_another_guest_mount_point(self):
        mount = "OPTEE_MOUNT=/mnt/other"
        self.assertNotEqual(var("OPTEE_STACK_KEY"), var("OPTEE_STACK_KEY", mount))
        built, _ = self.stack("built", "another mount", var("OPTEE_TFW_KEY", mount), var("OPTEE_STACK_KEY", mount))
        tar = self.pack(built, mount)
        cache, root = self.stack("leg", "the saving commit")
        self.refused(cache, root, tar, "not this tree's " + var("OPTEE_TFW_KEY"))

    def test_tools_removes_a_stack_synced_under_another_key_and_the_sync_records_it(self):
        nohost = "OPTEE_HOST_CMDS=tfw-no-such-command:none"
        for name, key in (("other", var("OPTEE_STACK_KEY", "OPTEE_MANIFEST_COMMIT=0")), ("old", ""),
                          ("same", var("OPTEE_STACK_KEY"))):
            with self.subTest(synced=name):
                cache, root = self.stack(name, "a warm build")
                with open(os.path.join(root, ".tfw-synced"), "w", encoding="utf-8") as f:
                    f.write(key + "\n")
                rc, out = make("optee-tools", "OPTEE_CACHE=" + cache, nohost)
                self.assertNotEqual(rc, 0, out)
                self.assertIn("missing tfw-no-such-command", out)
                self.assertEqual(os.path.exists(root), name == "same", out)
                self.assertEqual("removing it" in out, name != "same", out)
        cache = os.path.join(self.tmp, "fresh")
        synced = os.path.join(cache, self.release, ".tfw-synced")
        rc, out = make("-n", "OPTEE_CACHE=" + cache, synced)
        self.assertEqual(rc, 0, out)
        self.assertIn("echo '%s' > %s" % (var("OPTEE_STACK_KEY"), synced), out)

    def test_optee_qemu_drops_the_ta_and_checker_builds_of_another_key(self):
        outs = ("tfw/ta/x.ta", "tfw/vault/x.ta", "tfw/check/tfw-ta-check")
        for name, stamp in (("same", var("OPTEE_TFW_KEY")), ("other", "0123456789ab"), ("none", None)):
            with self.subTest(stamp=name):
                cache, root = self.stack(name, "a warm build", stamp)
                for rel in outs:
                    os.makedirs(os.path.dirname(os.path.join(root, rel)), exist_ok=True)
                    with open(os.path.join(root, rel), "w", encoding="utf-8") as f:
                        f.write("another tree's build")
                rc, out = make("--eval", "tfw-fresh: ; $(optee-tfw-fresh)", "tfw-fresh", "OPTEE_CACHE=" + cache)
                self.assertEqual(rc, 0, out)
                for rel in outs:
                    self.assertEqual(os.path.exists(os.path.join(root, rel)), name == "same", rel)
        rc, out = make("-n", "--assume-old=optee-tools", "OPTEE_CACHE=" + os.path.join(self.tmp, "n"), "optee-qemu")
        self.assertEqual(rc, 0, out)
        self.assertLess(out.index("/tfw/check"), out.index("rm -f "), out)

    def test_a_boot_builds_first_unless_the_output_is_from_the_present_sources(self):
        # A stub in MAKE's place records each make a recipe starts, and fails it.
        log, stub = os.path.join(self.tmp, "make.log"), os.path.join(self.tmp, "make-stub")
        with open(stub, "w", encoding="utf-8") as f:
            f.write("#!/bin/sh\necho \"$*\" >> '%s'\nexit 1\n" % log)
        os.chmod(stub, 0o755)
        for target in ("optee-run", "integration-test-optee-tachk"):
            for name, stamp in (("same", var("OPTEE_TFW_KEY")), ("other", "0123456789ab"),
                                ("none", None)):
                with self.subTest(target=target, stamp=name):
                    cache, _ = self.stack(target + "-" + name, "a warm build", stamp)
                    with open(log, "w", encoding="utf-8"):
                        pass
                    # No outcome succeeds: the build is the stub, and the stack has no QEMU.
                    rc, out = make(target, "OPTEE_CACHE=" + cache, "OPTEE_GUEST_CMD=true",
                                   "MAKE=" + stub)
                    self.assertNotEqual(rc, 0, out)
                    with open(log, encoding="utf-8") as f:
                        built = "optee-qemu" in f.read().split()
                    self.assertEqual(built, name != "same", out)

    def test_a_failed_install_leaves_no_ready_marker(self):
        built, _ = self.built("built", "this commit")
        tar = self.pack(built)
        cache, root = self.stack("leg", "the saving commit", var("OPTEE_TFW_KEY"))
        check = os.path.join(root, "tfw/overlay/usr/bin/tfw-ta-check")
        os.remove(check)
        os.makedirs(os.path.join(check, "busy"))
        rc, out = make("optee-qemu-unpack", "OPTEE_CACHE=" + cache, "OPTEE_PREBUILT=" + tar)
        self.assertNotEqual(rc, 0, out)
        for marker in (".tfw-prebuilt", ".tfw-built-vault"):
            self.assertFalse(os.path.exists(os.path.join(root, marker)), marker)
        self.assertEqual([n for n in os.listdir(root) if n.startswith(".tfw-unpack")], [])

    def test_unpack_drops_the_restored_stacks_ta_and_checker_builds(self):
        # #1603: the installed stamp vouches for the payload alone; the restored stack's
        # build outputs, of the saving commit, would otherwise pass as current.
        built, _ = self.built("built", "this commit")
        tar = self.pack(built)
        cache, root = self.stack("leg", "the saving commit", var("OPTEE_TFW_KEY"))
        outs = ("tfw/ta/x.ta", "tfw/vault/x.ta", "tfw/check/tfw-ta-check")
        for rel in outs:
            os.makedirs(os.path.dirname(os.path.join(root, rel)), exist_ok=True)
            with open(os.path.join(root, rel), "w", encoding="utf-8") as f:
                f.write("the saving commit's build")
        rc, out = make("optee-qemu-unpack", "OPTEE_CACHE=" + cache, "OPTEE_PREBUILT=" + tar)
        self.assertEqual(rc, 0, out)
        for rel in outs:
            self.assertFalse(os.path.exists(os.path.join(root, rel)), rel)
        self.assertEqual(self.read(root, "tfw/overlay/usr/bin/tfw-ta-check"), "this commit check")

    def test_unpack_refuses_a_symlink_or_directory_in_place_of_a_payload_file(self):
        # #1603: a member of the right name that is not a regular file fails before either marker is removed.
        for kind in ("dangling", "inside", "directory"):
            with self.subTest(member=kind):
                built, broot = self.built("built-" + kind, "this commit")
                tar = self.pack(built)
                staged = os.path.join(self.tmp, "staged-" + kind)
                os.makedirs(staged)
                subprocess.run(["tar", "-C", staged, "-xf", tar], check=True)
                rootfs = os.path.join(staged, "out-br/images/rootfs.cpio.gz")
                os.remove(rootfs)
                if kind == "dangling":
                    os.symlink("/nonexistent/rootfs.cpio.gz", rootfs)
                elif kind == "inside":
                    os.symlink("../../.tfw-prebuilt", rootfs)
                else:
                    os.makedirs(rootfs)
                bad = os.path.join(self.tmp, "bad-%s.tar" % kind)
                subprocess.run(["tar", "-C", staged, "-cf", bad, *var("OPTEE_PREBUILT_FILES").split()],
                               check=True)
                cache, root = self.stack("leg-" + kind, "the saving commit", var("OPTEE_TFW_KEY"))
                # tar lists a directory as `name/`, so the member check refuses it first.
                why = "holds no out-br/images/rootfs.cpio.gz" if kind == "directory" else \
                      "rootfs.cpio.gz is not a regular file"
                self.refused(cache, root, bad, why)
                for marker in (".tfw-prebuilt", ".tfw-built-vault"):
                    self.assertTrue(os.path.exists(os.path.join(root, marker)), marker)
                self.assertEqual([n for n in os.listdir(root) if n.startswith(".tfw-unpack")], [])

    def test_tools_refuses_a_sync_marker_it_cannot_read(self):
        # #1603: a read error is not an absent marker; the stack is kept and nothing is synced.
        cache, root = self.stack("unreadable", "a warm build")
        os.makedirs(os.path.join(root, ".tfw-synced"))
        rc, out = make("optee-tools", "OPTEE_CACHE=" + cache, "OPTEE_HOST_CMDS=tfw-no-such-command:none")
        self.assertNotEqual(rc, 0, out)
        self.assertIn("cannot read the sync marker", out)
        self.assertNotIn("missing tfw-no-such-command", out)
        self.assertTrue(os.path.exists(os.path.join(root, ".tfw-built-vault")), out)

    def test_unpack_refuses_a_build_of_other_ta_sources_and_changes_nothing(self):
        built, _ = self.built("built", "other sources")
        tar = self.pack(built)
        cache, root = self.stack("leg", "the saving commit")
        checkout = os.path.join(self.tmp, "checkout")
        for d in ("mk", "optee"):
            shutil.copytree(os.path.join(REPO, d), os.path.join(checkout, d))
        with open(os.path.join(checkout, "optee", "vault", "Makefile"), "a", encoding="utf-8") as f:
            f.write("# a changed TA source\n")
        self.refused(cache, root, tar, "not this tree's", "-f", "mk/optee.mk", cwd=checkout)

    def test_unpack_refuses_a_build_of_another_maintenance_identity(self):
        maint = ("TFW_VAULT_MAINT_LOGIN=0x00000006u", "TFW_VAULT_MAINT_UUID=" + ",".join(["0x01"] * 16))
        built, _ = self.built("built", "another identity", *maint)
        tar = self.pack(built, *maint)
        cache, root = self.stack("leg", "the saving commit")
        self.refused(cache, root, tar, "not this tree's")

    def test_pack_refuses_a_stack_built_from_other_inputs_or_never_stamped(self):
        for name, stamp in (("stale", var("OPTEE_TFW_KEY", "OPTEE_VAULT_DATA_SIZE=4096")), ("none", None)):
            cache, _ = self.stack(name, "an old build", stamp)
            rc, out = make("optee-qemu-pack", "OPTEE_CACHE=" + cache)
            self.assertNotEqual(rc, 0, out)
            self.assertIn("run optee-qemu", out)

    def test_unpack_refuses_a_tar_short_of_the_payload_and_extracts_only_the_payload(self):
        built, broot = self.built("built", "this commit")
        tar = os.path.join(self.tmp, "short.tar")
        subprocess.run(["tar", "-C", broot, "-cf", tar, ".tfw-prebuilt", "tfw/overlay"], check=True)
        cache, root = self.stack("leg", "the saving commit")
        self.refused(cache, root, tar, "holds no out-br/images/rootfs.cpio.gz")
        with open(os.path.join(broot, "extra"), "w", encoding="utf-8") as f:
            f.write("not the payload")
        tar = self.pack(built)
        subprocess.run(["tar", "-C", broot, "-rf", tar, "extra"], check=True)
        rc, out = make("optee-qemu-unpack", "OPTEE_CACHE=" + cache, "OPTEE_PREBUILT=" + tar)
        self.assertEqual(rc, 0, out)
        self.assertFalse(os.path.exists(os.path.join(root, "extra")))

    def test_the_key_follows_the_vault_heap(self):
        self.assertRegex(var("OPTEE_TFW_KEY"), r"^[0-9a-f]{12}$")
        self.assertNotEqual(var("OPTEE_TFW_KEY"), var("OPTEE_TFW_KEY", "OPTEE_VAULT_DATA_SIZE=4096"))
        for maint in ("TFW_VAULT_MAINT_LOGIN=6", "TFW_VAULT_MAINT_UUID=1,2"):
            self.assertNotEqual(var("OPTEE_TFW_KEY"), var("OPTEE_TFW_KEY", maint))

    def test_pack_and_unpack_refuse_without_a_stack_or_a_tar(self):
        cache = os.path.join(self.tmp, "none")
        rc, out = make("optee-qemu-pack", "OPTEE_CACHE=" + cache)
        self.assertNotEqual(rc, 0, out)
        self.assertIn("no optee-qemu build", out)
        rc, out = make("optee-qemu-unpack", "OPTEE_CACHE=" + cache, "OPTEE_PREBUILT=x.tar")
        self.assertNotEqual(rc, 0, out)
        self.assertIn("no restored stack", out)
        cache, _ = self.stack("leg", "old")
        rc, out = make("optee-qemu-unpack", "OPTEE_CACHE=" + cache,
                       "OPTEE_PREBUILT=" + os.path.join(self.tmp, "missing.tar"))
        self.assertNotEqual(rc, 0, out)
        self.assertIn("is no file", out)

    def test_ci_builds_optee_qemu_once_and_every_leg_unpacks_it(self):
        with open(os.path.join(REPO, ".github", "workflows", "ci.yml"), encoding="utf-8") as f:
            ci = f.read()
        jobs = {n: re.search(r"\n  %s:\n(.*?)\n  [a-z][a-z0-9-]*:\n" % n, ci, re.S)
                for n in ("optee-stack", "optee")}
        stack, legs = jobs["optee-stack"].group(1), jobs["optee"].group(1)
        self.assertIn('scripts/optee-stack-build.sh "$OPTEE_DIR" "$RUNNER_TEMP/optee-qemu.tar"', stack)
        self.assertRegex(stack, r"upload-artifact@.*\n\s+with:\n\s+name: optee-qemu\n")
        # A failed leg can be re-run alone for 30 days (GitHub's re-run window): the artifact outlives it.
        self.assertGreaterEqual(int(re.search(r"optee-qemu\.tar\n\s+retention-days: (\d+)", stack).group(1)), 30)
        # ci-template v1.86.3: one retry of a failed download. No registry holds
        # the build, so a failed retry fails the leg.
        loads = [s for s in re.split(r"(?m)^(?=      - )", legs) if "download-artifact@" in s]
        self.assertEqual(len(loads), 2)
        for s in loads:
            self.assertRegex(s, r"(?m)^        with:\n\s+name: optee-qemu$")
        self.assertEqual(["continue-on-error" in s for s in loads], [True, False])
        self.assertIn('"make optee-qemu-unpack OPTEE_CACHE=/var/cache/tfw-optee '
                      'OPTEE_PREBUILT=optee-qemu.tar && make $OPTEE_TARGETS', legs)
        self.assertIsNone(re.search(r"make optee-qemu(?![-\w])", legs), "a leg runs optee-qemu")
        with open(os.path.join(REPO, "scripts", "optee-stack-build.sh"), encoding="utf-8") as f:
            build = f.read()
        self.assertIn("optee-qemu-pack OPTEE_CACHE=$c\" >\"$pack\"", build)

    def produce(self, save):
        """Run scripts/optee-stack-build.sh with make and the image runner stubbed; return the
        command it ran in the image, the cache save it asked for and the pack file."""
        scripts, bin_ = os.path.join(self.tmp, "scripts"), os.path.join(self.tmp, "bin")
        os.makedirs(scripts)
        os.makedirs(bin_)
        shutil.copy(os.path.join(REPO, "scripts", "optee-stack-build.sh"), scripts)
        log = os.path.join(self.tmp, "image.log")
        stubs = {os.path.join(bin_, "make"): '[ "$1" = -s ] && echo tfw-optee:stub; exit 0\n',
                 os.path.join(scripts, "in-toolchain-image.sh"):
                 'printf \'%s\\n%s\\n\' "$2" "$IN_IMAGE_CACHE_SAVE" > "$TFW_LOG"; printf the-tar\n'}
        for path, text in stubs.items():
            with open(path, "w", encoding="utf-8") as f:
                f.write("#!/bin/sh\n" + text)
            os.chmod(path, 0o755)
        env = dict(os.environ, PATH=bin_ + os.pathsep + os.environ["PATH"], OPTEE_STACK_SAVE=save, TFW_LOG=log)
        env.pop("DEVCACHE_GOPROXY", None)
        pack = os.path.join(self.tmp, "optee-qemu.tar")
        subprocess.run(["bash", os.path.join(scripts, "optee-stack-build.sh"),
                        os.path.join(self.tmp, "cache"), pack], env=env, check=True)
        with open(log, encoding="utf-8") as f:
            cmd, saved = f.read().splitlines()
        with open(pack, encoding="utf-8") as f:
            return cmd, saved, f.read()

    def test_the_producer_runs_optee_qemu_once_then_packs_on_a_hit_and_a_miss(self):
        for save in ("0", "1"):
            with self.subTest(hit=save == "0"):
                shutil.rmtree(self.tmp)
                os.makedirs(self.tmp)
                cmd, saved, pack = self.produce(save)
                self.assertEqual(re.findall(r"\bmake(?: -\S+)* (optee-[a-z-]+)", cmd),
                                 ["optee-tools", "optee-qemu", "optee-qemu-pack"], cmd)
                self.assertEqual(saved, save)
                self.assertEqual(pack, "the-tar")


class OpteeNotInCi(unittest.TestCase):

    def test_no_stage_names_an_optee_target(self):
        with open(os.path.join(REPO, "mk", "stages.mk"), encoding="utf-8") as f:
            stages = f.read()
        self.assertIsNone(re.search(r"\boptee-", stages))


if __name__ == "__main__":
    unittest.main()
