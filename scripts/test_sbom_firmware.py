#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# `make sbom-one` lists what the objects of one image read. The BOM is written
# by the real recipe in mk/release.mk over a fixture of .d files. Only the
# toolchain is stood in for (`-o` keeps make from building the image, ARCH_CC
# and DPKG_QUERY answer for the installed packages), so this runs where there
# is no avr-gcc. The validator is the real one: a missing `cyclonedx` fails.

import hashlib
import json
import os
import re
import subprocess
import tempfile
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
_ROOT = os.path.dirname(_HERE)
_TABLE = os.path.join(_HERE, "sbom-components.json")
_MANIFEST = "test/third_party/MANIFEST.md"

UECC = "src/third_party/micro-ecc"
DONNA = "src/third_party/ed25519-donna"
LWIP = "third_party/lwip"

FAKE_CC = """#!/bin/sh
case $1 in
-dumpversion) echo 0.0.0-fake ;;
-print-file-name=libc.a) echo %s ;;
esac
"""
# Answers for one installed package, which owns the libc.a that FAKE_CC names.
FAKE_DPKG_QUERY = """#!/bin/sh
for last; do :; done
if [ "$1" = -S ]; then echo "%s:all: $last"; else echo "%s 9.9-$last"; fi
"""


def read(path):
    with open(os.path.join(_ROOT, path), encoding="utf-8") as f:
        return f.read()


class SbomOne(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = tmp.name
        self.rel = os.path.join(self.tmp, "release")
        self.libc = os.path.join(self.tmp, "libc.a")
        with open(self.libc, "w", encoding="ascii"):
            pass
        self.cc = self._tool("fake-gcc", FAKE_CC % self.libc)
        self.install("avr-libc")

    def install(self, package, status="installed"):
        """Let package own the compiler's libc.a, in dpkg's status."""
        self.dpkg_query = self._tool("dpkg-query", FAKE_DPKG_QUERY % (package, status))

    def _tool(self, name, body):
        path = os.path.join(self.tmp, name)
        with open(path, "w", encoding="ascii") as f:
            f.write(body)
        os.chmod(path, 0o755)
        return path

    def _object(self, name, *sources):
        """An object of the image, by the .d file the compiler wrote for it."""
        obj = os.path.join(self.tmp, name + ".o")
        with open(obj[:-2] + ".d", "w", encoding="ascii") as f:
            f.write(f"{obj}: " + " \\\n ".join(sources) + "\n")
            f.writelines(f"{header}:\n" for header in sources[1:])
        return obj

    def make(self, *objects, app=(), board="atmega2560", tier="soft", make_vars=()):
        target = os.path.join(self.tmp, "fw")
        return subprocess.run(
            ["make", "-s", "--no-print-directory", "-C", _ROOT, "-o", target + ".elf",
             "sbom-one", f"BOARD={board}", f"CRYPTO={tier}", f"TARGET={target}",
             f"REL_DIR={self.rel}", "SOURCE_COMMIT=0000000", f"ARCH_CC={self.cc}",
             f"DPKG_QUERY={self.dpkg_query}", "FW_OBJS=" + " ".join(objects),
             "APP_FW_OBJS=" + " ".join(app), *make_vars],
            capture_output=True, text=True, check=False)

    def bom(self, *objects, board="atmega2560", tier="soft", **kwargs):
        run = self.make(*objects, board=board, tier=tier, **kwargs)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        with open(os.path.join(self.rel, f"{board}-{tier}.cdx.json"), encoding="utf-8") as f:
            return json.load(f)

    def components(self, *objects, **kwargs):
        return {c["name"]: c for c in self.bom(*objects, **kwargs)["components"]}

    def refused(self, *objects, **kwargs):
        """make's output for an image that gets no BOM."""
        run = self.make(*objects, **kwargs)
        self.assertNotEqual(run.returncode, 0)
        self.assertEqual(os.listdir(self.rel) if os.path.isdir(self.rel) else [], [])
        return run.stdout + run.stderr

    def test_a_component_is_listed_only_when_an_object_read_it(self):
        toolchain = {"fake-gcc", "avr-libc"}
        main = self._object("main", "src/main.c", "include/tfw/version.h")
        uecc = self._object("uECC", f"{UECC}/uECC.c", f"{UECC}/uECC.h")
        donna = self._object("verify", "boot/verify/verify.c", f"{DONNA}/ed25519.h")
        lwip = self._object("tcp", os.path.join(_ROOT, LWIP, "src/core/tcp.c"))
        self.assertEqual(set(self.components(main)), toolchain)
        self.assertEqual(set(self.components(main, uecc)), toolchain | {"micro-ecc"})
        self.assertEqual(set(self.components(main, donna, lwip)),
                         toolchain | {"ed25519-donna", "lwIP"})
        self.assertEqual(set(self.components(main, app=[uecc])), toolchain | {"micro-ecc"})

    def test_an_object_without_its_d_file_fails_the_target(self):
        main = self._object("main", "src/main.c")
        self.assertIn("bench.d", self.refused(main, os.path.join(self.tmp, "bench.o")))

    def test_an_image_that_links_tfm_libraries_is_refused(self):
        out = self.refused(self._object("main", "src/main.c"), board="mps2-an505",
                           make_vars=["TZ=1"])
        self.assertIn("no .d file names", out)

    def test_version_and_commit_come_from_the_pin_file(self):
        found = self.components(
            self._object("uECC", f"{UECC}/uECC.c"), self._object("ed25519", f"{DONNA}/ed25519.c"),
            self._object("tcp", f"{LWIP}/src/core/tcp.c"))
        pins = {c["name"]: (c["version"], c["pedigree"]["commits"][0]["uid"])
                for c in found.values() if "pedigree" in c}
        manifest = read(_MANIFEST)
        tag, commit = re.search(r"^## micro-ecc .*?^    tag +(\S+)\n    commit +(\S+)",
                                manifest, re.M | re.S).groups()
        donna = re.search(r"^## ed25519-donna .*?^    commit +(\S+)", manifest, re.M | re.S)[1]
        lwip = re.match(r"lwIP (\S+), tag \S+, commit (\S+)\n", read(f"{LWIP}/VERSION"))
        self.assertEqual(pins, {"micro-ecc": (tag, commit), "ed25519-donna": (donna, donna),
                                "lwIP": lwip.groups()})

    def test_the_toolchain_and_libc_are_components(self):
        main = self._object("main", "src/main.c")
        for tool in ("ARCH_CC", "DPKG_QUERY"):
            with self.subTest(tool + " fails"):
                self.refused(main, make_vars=[f"{tool}=false"])
        for board, libc, package in (("atmega2560", "avr-libc", "avr-libc"),
                                     ("mps2-an505", "newlib-nano", "libnewlib-arm-none-eabi")):
            with self.subTest(board):
                self.install(package)
                found = self.components(main, board=board)
                self.assertEqual({n: c["version"] for n, c in found.items()},
                                 {"fake-gcc": "0.0.0-fake", libc: "9.9-" + package})

    def test_the_libc_is_the_installed_package_of_the_compilers_libc(self):
        main = self._object("main", "src/main.c")
        self.install("picolibc-avr")
        self.assertIn("picolibc-avr", self.refused(main))
        self.install("avr-libc", status="config-files")
        self.assertIn("config-files", self.refused(main))
        self.install("avr-libc")
        # gcc prints the bare name of a file it does not find.
        self._tool("fake-gcc", FAKE_CC % "libc.a")
        self.assertIn("libc.a", self.refused(main))

    def test_a_vendored_tree_names_its_patches_and_its_pin_file(self):
        found = self.components(
            self._object("uECC", f"{UECC}/uECC.c"), self._object("ed25519", f"{DONNA}/ed25519.c"),
            self._object("tcp", f"{LWIP}/src/core/tcp.c"))
        patches = re.findall(r"^- `(patches/\S+\.patch)`", read(_MANIFEST), re.M)
        self.assertTrue(patches)
        self.assertEqual([p["diff"]["url"] for p in found["micro-ecc"]["pedigree"]["patches"]],
                         [f"{UECC}/{p}" for p in patches])
        for name, pin_file in (("micro-ecc", _MANIFEST), ("ed25519-donna", _MANIFEST),
                               ("lwIP", f"{LWIP}/VERSION")):
            with self.subTest(name):
                if name != "micro-ecc":
                    self.assertNotIn("patches", found[name]["pedigree"])
                reference, = found[name]["externalReferences"]
                digest = hashlib.sha256(read(pin_file).encode()).hexdigest()
                self.assertEqual((reference["url"], reference["hashes"]),
                                 (pin_file, [{"alg": "SHA-256", "content": digest}]))

    def test_the_default_version_is_the_version_file(self):
        bom = self.bom(self._object("main", "src/main.c"))
        self.assertEqual(bom["metadata"]["component"]["version"], read("VERSION").strip())

    def test_a_board_whose_tiers_cannot_be_read_fails_make_sbom(self):
        # The board that fails comes first, so the tiers of the next one are still written.
        fake = self._tool("make", """#!/bin/sh
case "$*" in
*board-tiers*BOARD=broken*) exit 1 ;;
*board-tiers*) echo soft ;;
esac
""")
        for boards, code in (("good", 0), ("broken good", 2)):
            with self.subTest(boards):
                run = subprocess.run(
                    ["make", "-s", "--no-print-directory", "-C", _ROOT, "sbom", f"MAKE={fake}",
                     f"FIRMWARE_BOARDS={boards}", f"REL_DIR={self.rel}"],
                    capture_output=True, text=True, check=False)
                self.assertEqual(run.returncode, code, run.stdout + run.stderr)

    def test_the_bom_validates(self):
        main = self._object("main", "src/main.c")
        for validator in ("false", os.path.join(self.tmp, "missing")):
            with self.subTest(validator):
                self.refused(main, make_vars=[f"CYCLONEDX={validator}"])
        uecc = self._object("uECC", f"{UECC}/uECC.c")
        bom = self.bom(main, uecc, make_vars=["VERSION=1.2.3"])
        image = bom["metadata"]["component"]
        self.assertEqual((image["type"], image["name"], image["version"]),
                         ("firmware", "atmega2560-soft", "1.2.3"))
        self.assertEqual(image["pedigree"]["commits"], [{"uid": "0000000"}])
        path = os.path.join(self.rel, "atmega2560-soft.cdx.json")
        check = ["cyclonedx", "validate", "--input-format", "json", "--input-version", "v1_6",
                 "--fail-on-errors", "--input-file"]
        run = subprocess.run([*check, path], capture_output=True, text=True, check=False)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_a_vendored_source_with_no_table_entry_fails_the_target(self):
        for source in ("src/third_party/newlib/x.c", "third_party/newlib/x.h"):
            with self.subTest(source):
                out = self.refused(self._object("x", "src/main.c", source))
                self.assertIn(os.path.dirname(source), out)


class Table(unittest.TestCase):
    def setUp(self):
        with open(_TABLE, encoding="utf-8") as f:
            self.table = json.load(f)

    def test_every_vendored_tree_has_an_entry(self):
        trees = {f"{parent}/{e.name}"
                 for parent in ("src/third_party", "third_party", "test/third_party")
                 for e in os.scandir(os.path.join(_ROOT, parent)) if e.is_dir()}
        self.assertEqual({c["tree"] for c in self.table if "tree" in c}, trees)
        for c in self.table:
            for key in ("pin_file", "licence_file"):
                if key in c:
                    self.assertTrue(os.path.isfile(os.path.join(_ROOT, c[key])), c[key])

    def test_no_entry_holds_a_version(self):
        keys = {"name", "tree", "package", "pin_file", "pin_section", "version_key",
                "commit_key", "licence", "licence_file"}
        for c in self.table:
            with self.subTest(c["name"]):
                self.assertLessEqual(set(c), keys)
                for key, value in c.items():
                    self.assertNotRegex(value, r"\d+\.\d+|[0-9a-f]{8,}", key)


if __name__ == "__main__":
    unittest.main()
