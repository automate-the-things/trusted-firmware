# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# mk/app.mk's APP_DIR gate, the refusals an out-of-tree application meets
# before anything is compiled. app-image only echoes a path, so make parses the
# Makefile and stops: those tests need no compiler and build nothing.
#
# And that changing APP_COMMANDS relinks: AppCommandsRelinkTest builds tfwsim
# with an application in a temporary build directory, so it needs cc.

import os
import shutil
import subprocess
import tempfile
import unittest

_REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_MAKE = shutil.which("make")


@unittest.skipIf(_MAKE is None, "no make")
class AppMkGateTest(unittest.TestCase):
    def _make(self, app_mk, sources=(), write_app_mk=True):
        """Writes app_mk (and each source) into a fresh directory and runs
        make app-image with APP_DIR set to it: (returncode, stdout + stderr)."""
        with tempfile.TemporaryDirectory() as d:
            if write_app_mk:
                with open(os.path.join(d, "app.mk"), "w") as f:
                    f.write(app_mk)
            for src in sources:
                path = os.path.join(d, src)
                os.makedirs(os.path.dirname(path), exist_ok=True)
                with open(path, "w") as f:
                    f.write("void app_main(void) {}\n")
            env = dict(os.environ)
            for name in ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "APP_DIR"):
                env.pop(name, None)
            p = subprocess.run(
                [_MAKE, "-s", "--no-print-directory", "-C", _REPO,
                 "app-image", "APP_DIR=" + d],
                env=env, capture_output=True, text=True, timeout=60)
            return p.returncode, p.stdout + p.stderr

    def _refused(self, app_mk, message, sources=(), write_app_mk=True):
        rc, out = self._make(app_mk, sources, write_app_mk)
        self.assertNotEqual(rc, 0, out)
        self.assertIn(message, out)

    def test_valid_app_accepted(self):
        rc, out = self._make("APP_NAME := ok\nAPP_SRCS := a.c\n", ["a.c"])
        self.assertEqual(rc, 0, out)
        self.assertIn("app-ok", out)

    def test_nested_src_accepted(self):
        rc, out = self._make(
            "APP_NAME := ok\nAPP_SRCS := sub/a.c\n", ["sub/a.c"])
        self.assertEqual(rc, 0, out)
        self.assertIn("app-ok", out)

    def test_dotted_names_accepted(self):
        # Only a ".." path component climbs; a name with two dots does not.
        for src in ("a..b.c", "sub/..x/a.c"):
            with self.subTest(src=src):
                rc, out = self._make(
                    "APP_NAME := ok\nAPP_SRCS := %s\n" % src, [src])
                self.assertEqual(rc, 0, out)
                self.assertIn("app-ok", out)

    def test_fifteen_character_name_accepted(self):
        rc, out = self._make(
            "APP_NAME := abcdefghijklmno\nAPP_SRCS := a.c\n", ["a.c"])
        self.assertEqual(rc, 0, out)
        self.assertIn("app-abcdefghijklmno", out)

    def test_bad_names_refused(self):
        for name in ("abcdefghijklmnop", "Bad", "-ab"):
            with self.subTest(name=name):
                self._refused(
                    "APP_NAME := %s\nAPP_SRCS := a.c\n" % name,
                    "at most 15 characters", ["a.c"])

    def test_no_app_mk_refused(self):
        self._refused("", "has no app.mk", write_app_mk=False)

    def test_empty_srcs_refused(self):
        self._refused("APP_NAME := ok\nAPP_SRCS :=\n", "APP_SRCS is empty")

    def test_escaping_srcs_refused(self):
        # A ".." anywhere, not only at the start, lets an object path climb.
        # An escaping second entry is refused too, beside a first that exists.
        for src in ("/a.c", "../a.c", "sub/../../a.c", "sub/../a.c",
                    "a.c sub/../b.c"):
            with self.subTest(src=src):
                self._refused(
                    "APP_NAME := ok\nAPP_SRCS := %s\n" % src,
                    "relative paths inside the application directory",
                    ["a.c"])

    def test_not_c_refused(self):
        self._refused("APP_NAME := ok\nAPP_SRCS := a.h\n", "not .c", ["a.h"])

    def test_missing_src_refused(self):
        self._refused(
            "APP_NAME := ok\nAPP_SRCS := a.c b.c\n", "do not exist", ["a.c"])

    def test_app_commands_other_than_yes_refused(self):
        self._refused(
            "APP_NAME := ok\nAPP_SRCS := a.c\nAPP_COMMANDS := maybe\n",
            "APP_COMMANDS", ["a.c"])

    def test_app_commands_yes_accepted(self):
        rc, out = self._make(
            "APP_NAME := ok\nAPP_SRCS := a.c\nAPP_COMMANDS := yes\n", ["a.c"])
        self.assertEqual(rc, 0, out)
        self.assertIn("app-ok", out)


# The hook-less application: example.c with its command hook renamed, so it
# defines every hook but tfw_app_command (tfw/app.h's prototype is renamed with
# it).
_NOCMD_C = ('#define tfw_app_command example_unused_command\n'
            '#include "example.c"\n')


@unittest.skipIf(_MAKE is None, "no make")
@unittest.skipIf(shutil.which("cc") is None, "no cc")
class AppCommandsRelinkTest(unittest.TestCase):
    """APP_COMMANDS does not change the image's path, so an incremental build
    after it changes must still relink: the hook missing, or defined twice,
    fails the build instead of the old binary being kept."""

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.app = os.path.join(tmp.name, "app")
        self.build = os.path.join(tmp.name, "build")
        os.makedirs(self.app)
        shutil.copy(os.path.join(_REPO, "test", "app", "example", "example.c"),
                    self.app)
        with open(os.path.join(self.app, "nocmd.c"), "w") as f:
            f.write(_NOCMD_C)

    def _app_mk(self, srcs, commands):
        with open(os.path.join(self.app, "app.mk"), "w") as f:
            f.write("APP_NAME := relink-t\nAPP_SRCS := %s\n" % srcs)
            if commands:
                f.write("APP_COMMANDS := yes\n")

    def _make(self, *args):
        env = dict(os.environ)
        for name in ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "APP_DIR"):
            env.pop(name, None)
        p = subprocess.run(
            [_MAKE, "--no-print-directory", "-C", _REPO] + list(args)
            + ["APP_DIR=" + self.app, "BUILD_DIR=" + self.build],
            env=env, capture_output=True, text=True, timeout=600)
        return p.returncode, p.stdout + p.stderr

    def _built(self):
        rc, out = self._make("tfwsim")
        self.assertEqual(rc, 0, out)

    def test_commands_turned_on_relinks(self):
        self._app_mk("nocmd.c", commands=False)
        self._built()
        self._app_mk("nocmd.c", commands=True)
        rc, out = self._make("tfwsim")
        self.assertNotEqual(rc, 0, out)
        self.assertIn("tfw_app_command", out)
        self.assertIn("undefined reference", out)

    def test_commands_turned_off_relinks(self):
        self._app_mk("example.c", commands=True)
        self._built()
        self._app_mk("example.c", commands=False)
        rc, out = self._make("tfwsim")
        self.assertNotEqual(rc, 0, out)
        self.assertIn("tfw_app_command", out)
        self.assertIn("multiple definition", out)

    def test_unchanged_selection_does_not_relink(self):
        self._app_mk("example.c", commands=True)
        self._built()
        rc, host_dir = self._make("-s", "host-dir")
        self.assertEqual(rc, 0, host_dir)
        image = os.path.join(_REPO, host_dir.strip(), "tfwsim-app-relink-t")
        before = os.stat(image).st_mtime_ns
        self._built()
        self.assertEqual(os.stat(image).st_mtime_ns, before)

    def test_firmware_link_depends_on_the_selection(self):
        # No firmware build: avr-gcc may be missing. make's database lists
        # the ELF's prerequisites without running a recipe.
        self._app_mk("example.c", commands=True)
        rc, out = self._make("-pn", "firmware", "BOARD=atmega328p")
        elf = [line for line in out.splitlines()
               if ":" in line
               and line.split(":", 1)[0].endswith("trusted-firmware.elf")]
        self.assertTrue(elf, "no trusted-firmware.elf rule in make -pn")
        self.assertTrue(any("app-config.txt" in line for line in elf),
                        "\n".join(elf))


@unittest.skipIf(_MAKE is None, "no make")
class AppHeaderSetsTest(unittest.TestCase):
    """app-header-check compiles under the flag sets the builds use, read from
    their own variables for each board, less the flags host gcc cannot take.
    app-header-sets prints them; make parses the Makefile and compiles nothing."""

    def _sets(self, board):
        env = dict(os.environ)
        for name in ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "APP_DIR",
                     "HOST_BOARD"):
            env.pop(name, None)
        p = subprocess.run(
            [_MAKE, "--no-print-directory", "-s", "-C", _REPO,
             "app-header-sets", "BOARD=" + board],
            env=env, capture_output=True, text=True, timeout=120)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        sets = {}
        for line in p.stdout.splitlines():
            name, flags = line.split(": ", 1)
            sets[name] = flags.split()
        return sets

    def test_cortex_m_board_takes_the_firmware_set_without_machine_flags(self):
        sets = self._sets("mps2-an505")
        self.assertEqual(sorted(sets), ["fw"])
        fw = sets["fw"]
        for want in ("-Iinclude", "-Isrc/hal/cortex-m/app",
                     "-Iboards/mps2-an505", "-Werror=vla", "-fsyntax-only"):
            self.assertIn(want, fw)
        for flag in fw:
            self.assertFalse(flag.startswith(("-m", "-O", "-g", "-specs")),
                             flag)
            self.assertNotIn(flag, ("-flto", "-ffunction-sections"))
        self.assertFalse([f for f in fw if f.startswith("-Isrc")
                          and f != "-Isrc/hal/cortex-m/app"], fw)

    def test_host_board_also_takes_the_host_set(self):
        sets = self._sets("atmega328p")
        self.assertEqual(sorted(sets), ["fw", "host"])
        self.assertIn("-Isrc/hal/avr/app", sets["fw"])
        self.assertNotIn("-Isrc/hal/avr", sets["fw"])
        self.assertIn("-Itest/mock/app", sets["host"])
        self.assertNotIn("-Itest/mock", sets["host"])
        self.assertIn("-Iboards/atmega328p", sets["host"])
        self.assertIn("-DTFW_FEATURE_ATTEST=1", sets["host"])
        self.assertFalse([f for f in sets["host"] if f.startswith("-Isrc")])

    def test_esp32_board_also_takes_the_esp_set(self):
        sets = self._sets("esp32-qemu")
        self.assertEqual(sorted(sets), ["esp", "fw"])
        esp = sets["esp"]
        for want in ("-Iinclude", "-Isrc/hal/esp32/app",
                     "-Iboards/esp32-qemu", "-fsyntax-only"):
            self.assertIn(want, esp)
        self.assertNotIn("-Isrc/hal/esp32", esp)
        self.assertEqual(
            [f for f in esp if f.startswith("-DTFW_BOARD_HEADER=")],
            ["-DTFW_BOARD_HEADER='\"board_profile.h\"'"])


@unittest.skipIf(_MAKE is None, "no make")
class AppSdkReleaseTest(unittest.TestCase):
    """app-sdk-check builds the example as the last release published it, from
    the snapshot under test/app/release-<tag>/. These tests compile nothing: the
    snapshot's checks fail before a compiler runs, and the planted snapshot is
    refused when make parses its app.mk."""

    def _snapshots(self):
        app = os.path.join(_REPO, "test", "app")
        return sorted(d for d in os.listdir(app)
                      if d.startswith("release-")
                      and os.path.isfile(os.path.join(app, d, "RELEASE")))

    def test_the_tree_holds_one_release_snapshot_that_is_not_empty(self):
        snaps = self._snapshots()
        self.assertEqual(len(snaps), 1, snaps)
        d = os.path.join(_REPO, "test", "app", snaps[0])
        with open(os.path.join(d, "RELEASE"), encoding="utf-8") as f:
            tag = f.read().strip()
        self.assertEqual("release-" + tag, snaps[0])
        with open(os.path.join(d, "app.mk"), encoding="utf-8") as f:
            app_mk = f.read()
        self.assertIn("APP_NAME := heartbeat\n", app_mk)
        srcs = [line.split(":=", 1)[1].split() for line in app_mk.splitlines()
                if line.startswith("APP_SRCS")]
        self.assertEqual(srcs, [["example.c"]])
        with open(os.path.join(d, "example.c"), encoding="utf-8") as f:
            self.assertIn("tfw_app_init", f.read())

    def _check(self, releases):
        env = dict(os.environ)
        for name in ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "APP_DIR"):
            env.pop(name, None)
        return subprocess.run(
            [_MAKE, "--no-print-directory", "-C", _REPO, "app-sdk-check",
             "APP_SDK_RELEASES=" + releases],
            env=env, capture_output=True, text=True, timeout=300)

    def _snapshot(self, tmp, app_mk, c_text="int x;\n", tag="v9.9.9-test"):
        d = os.path.join(tmp, "release-" + tag)
        os.mkdir(d)
        with open(os.path.join(d, "RELEASE"), "w", encoding="utf-8") as f:
            f.write(tag + "\n")
        with open(os.path.join(d, "app.mk"), "w", encoding="utf-8") as f:
            f.write(app_mk)
        if c_text is not None:
            with open(os.path.join(d, "example.c"), "w",
                      encoding="utf-8") as f:
                f.write(c_text)
        return d

    def test_no_snapshot_fails(self):
        p = self._check("")
        self.assertNotEqual(p.returncode, 0)
        self.assertIn("no release snapshot", p.stdout + p.stderr)

    def test_an_empty_snapshot_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = self._snapshot(tmp, "", c_text=None)
            p = self._check(d)
        self.assertNotEqual(p.returncode, 0)
        self.assertIn("the snapshot of v9.9.9-test", p.stdout + p.stderr)
        with tempfile.TemporaryDirectory() as tmp:
            d = self._snapshot(tmp, "APP_NAME := x\nAPP_SRCS := example.c\n",
                               c_text="")
            p = self._check(d)
        self.assertNotEqual(p.returncode, 0)
        self.assertIn("has an empty", p.stdout + p.stderr)

    def test_a_snapshot_that_does_not_build_fails_naming_the_release(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = self._snapshot(
                tmp, "APP_NAME := x\nAPP_SRCS := gone.c\n")
            p = self._check(d)
        out = p.stdout + p.stderr
        self.assertNotEqual(p.returncode, 0, out)
        self.assertIn("APP_SRCS names files that do not exist", out)
        self.assertIn("the example as release v9.9.9-test published it", out)
        self.assertIn("Never edit", out)


if __name__ == "__main__":
    unittest.main()
