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
from unittest import mock

import sbom_firmware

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
                with open(os.path.join(_ROOT, pin_file), "rb") as f:
                    digest = hashlib.sha256(f.read()).hexdigest()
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


class Entry(unittest.TestCase):
    """One entry, over a repository that holds its pin file and nothing else."""

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = tmp.name
        patch = mock.patch.object(sbom_firmware, "ROOT", self.root)
        patch.start()
        self.addCleanup(patch.stop)

    def entry(self, pins, **keys):
        with open(os.path.join(self.root, "PINS"), "wb") as f:
            f.write(pins)
        return {"name": "part", "pin_file": "PINS", "version_key": "KEY", **keys}

    def test_a_patched_tree_needs_no_commit(self):
        os.makedirs(os.path.join(self.root, "part/patches"))
        with open(os.path.join(self.root, "part/patches/1.patch"), "wb"):
            pass
        found = sbom_firmware.component(self.entry(b"KEY=1.2\n", tree="part"), "1.2")
        self.assertEqual(found["pedigree"],
                         {"patches": [{"type": "unofficial", "diff": {"url": "part/patches/1.patch"}}]})

    def test_a_version_is_the_whole_value_and_nothing_else(self):
        for line in ("KEY=1.2", 'KEY="1.2"', "KEY='1.2' # why", "KEY := 1.2", "KEY = 1.2",
                     "KEY ?= 1.2", "KEY ::= 1.2", "    KEY   1.2", "part 1, KEY 1.2, more",
                     "## KEY 1.2 (part)", "    KEY 1.2  (why)", "KEY 1.2, more"):
            with self.subTest(line):
                self.assertEqual(sbom_firmware.pin(self.entry(line.encode() + b"\n"), "KEY"), "1.2")
        for line in ("KEY += 1.2", "KEY != echo 1.2", 'KEY="1.2', 'KEY="1.2 rc"', "KEY=", "OTHER_KEY=1.2",
                     "KEY :=", "KEY ?=", "KEY := #why", "KEY := 1.2 rc", "KEY := 1.2,3", "KEY := 1.2 \\\n  rc",
                     "KEY := 1.2\\\nrc", "    KEY 1.2 rc", "part 1, KEY :="):
            with self.subTest(line), self.assertRaisesRegex(sbom_firmware.Refused, "PINS gives 0 values"):
                sbom_firmware.pin(self.entry(line.encode() + b"\n"), "KEY")

    def test_a_version_that_another_line_changes_is_refused(self):
        for line in ("KEY += x", "KEY+=x", "  KEY += x", "KEY +=", "KEY != echo x", "KEY :="):
            with self.subTest(line), self.assertRaisesRegex(sbom_firmware.Refused, "PINS gives 0 values"):
                sbom_firmware.pin(self.entry(f"KEY := 1.2\n{line}\n".encode()), "KEY")
        for line in ("KEY := 1.3", "  KEY = 1.2"):
            with self.subTest(line), self.assertRaisesRegex(sbom_firmware.Refused, "PINS gives 2 values"):
                sbom_firmware.pin(self.entry(f"KEY := 1.2\n{line}\n".encode()), "KEY")
        # Another name that holds this one changes nothing.
        found = sbom_firmware.pin(self.entry(b"KEY := 1.2\nKEY_B += x\nA_KEY += x\n# KEY += x\n"), "KEY")
        self.assertEqual(found, "1.2")

    def test_the_digest_is_of_the_bytes_of_the_pin_file(self):
        pins = b"KEY=1.2\r\n"
        reference, = sbom_firmware.component(self.entry(pins, tree="part"), "1.2")["externalReferences"]
        self.assertEqual(reference["hashes"],
                         [{"alg": "SHA-256", "content": hashlib.sha256(pins).hexdigest()}])


class OtherImages(unittest.TestCase):
    """The images ESP-IDF, TF-M and OP-TEE link, by the map each link leaves."""

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = tmp.name
        self.map = os.path.join(self.tmp, "image.map")
        self.cc = self._tool("fake-gcc", FAKE_CC % "none")
        # The owner of an archive is the first directory of its name.
        self.dpkg_query = self._tool("dpkg-query", """#!/bin/sh
for last; do :; done
if [ "$1" = -S ]; then p=${last#"%s/"}; echo "${p%%%%/*}: $last"; else echo "installed 9.9-$last"; fi
""" % os.path.realpath(self.tmp))
        self._tool("ninja", """#!/bin/sh
[ "$*" = "-C %s -t deps" ] && cat "%s/deps.txt"\n""" % (self.tmp, self.tmp))

    def _tool(self, name, body):
        path = os.path.join(self.tmp, name)
        with open(path, "w", encoding="ascii") as f:
            f.write(body)
        os.chmod(path, 0o755)
        return path

    def link(self, *inputs, discarded=(), lines=""):
        """The map of a link that places inputs, in the two forms GNU ld gives a
        section, and lines; of the first input, and of discarded, it drops a section."""
        with open(self.map, "w", encoding="ascii") as f:
            f.write("Archive member included to satisfy reference by file (symbol)\n\n"
                    "Discarded input sections\n\n")
            f.writelines(f" .bss           0x00000000       0x10 {i}\n" for i in (*inputs[:1], *discarded))
            f.write("\nLinker script and memory map\n\nLOAD linker stubs\n"
                    ".text           0x08000000      0x100 load address 0x20000000\n")
            f.writelines(f" .text          0x08000000       0x10 {i}\n" if n % 2 else
                         f" .text.a_name_longer_than_its_column\n                0x08000000       0x10 {i}\n"
                         for n, i in enumerate(inputs))
            f.write(lines)

    def compiled(self, *objects, status="VALID"):
        """What ninja keeps of each object of libmain.a: (<name>, <file it read>...)."""
        with open(os.path.join(self.tmp, "deps.txt"), "w", encoding="ascii") as f:
            for name, *files in objects:
                f.write(f"esp-idf/main/CMakeFiles/__idf_main.dir/src/{name}: "
                        f"#deps {len(files)}, deps mtime 17 ({status})\n")
                f.writelines(f"    {path}\n" for path in files)
                f.write("\n")

    def run_sbom(self, build, *args):
        if build == "esp_idf":
            args = ("--ninja", self.tmp, *args)
        return self.run_script("--build", build, *args)

    def run_script(self, *args):
        return subprocess.run(
            ["python3", "-B", os.path.join(_HERE, "sbom_firmware.py"), "--name", "image", "--version", "1",
             "--source-commit", "0", "--dpkg-query", self.dpkg_query, "--cc", self.cc, "--map", self.map, *args],
            capture_output=True, text=True, check=False, env={**os.environ, "PATH": f"{self.tmp}:{os.environ['PATH']}"})

    def versions(self, build, *args):
        run = self.run_sbom(build, *args)
        self.assertEqual(run.returncode, 0, run.stderr)
        found = {c["name"]: c["version"] for c in json.loads(run.stdout)["components"]}
        self.assertEqual(found.pop("fake-gcc"), "0.0.0-fake")
        return found

    def refused(self, build, *args):
        run = self.run_sbom(build, *args)
        self.assertEqual((run.returncode, run.stdout), (1, ""))
        return run.stderr

    def test_the_esp_idf_image_lists_the_components_it_links(self):
        self.link("esp-idf/main/libmain.a(main.c.obj)", "esp-idf/main/libmain.a(uECC.c.obj)",
                  "esp-idf/esp_system/libesp_system.a(panic.c.obj)", "esp-idf/heap/libheap.a(tlsf.c.obj)",
                  "esp-idf/heap/libheap.a(heap_caps.c.obj)", "esp-idf/freertos/libfreertos.a(tasks.c.obj)",
                  "esp-idf/mbedtls/mbedtls/library/libmbedcrypto.a(aes.c.obj)",
                  "/tools/xtensa-esp-elf/lib/libc.a(libc_a-memcpy.o)",
                  "CMakeFiles/trusted-firmware.elf.dir/project_elf_src_esp32.c.obj")
        self.compiled(("main.c.obj", os.path.join(_ROOT, "src/main.c")),
                      ("uECC.c.obj", os.path.join(_ROOT, UECC, "uECC.c")))
        idf = re.search(r"^ESP_IDF_VERSION *:= (\S+)", read("mk/arch/esp32.mk"), re.M)[1]
        found = self.versions("esp_idf", "--own", "libmain.a")
        self.assertRegex(found.pop("micro-ecc"), r"^v")
        self.assertEqual(found, dict.fromkeys(
            ("ESP-IDF", "esp-idf/tlsf", "esp-idf/freertos", "esp-idf/mbedtls", "esp-idf/newlib"), idf))

    def test_a_vendored_tree_of_ours_is_listed_when_a_placed_object_read_it(self):
        main = "esp-idf/main/libmain.a(main.c.obj)"
        ecc = ("uECC.c.obj", os.path.join(_ROOT, UECC, "uECC.c"))
        source = os.path.join(_ROOT, "src/main.c")
        # Compiled into libmain.a, and not taken by the link.
        self.compiled(("main.c.obj", source), ecc)
        self.link(main, discarded=["esp-idf/main/libmain.a(uECC.c.obj)"])
        self.assertEqual(self.versions("esp_idf", "--own", "libmain.a"), {})
        # By a header alone, named from the build directory.
        header = os.path.relpath(os.path.join(_ROOT, LWIP, "src/include/lwip/def.h"), os.path.realpath(self.tmp))
        self.compiled(("main.c.obj", source, header), ecc)
        self.assertEqual(set(self.versions("esp_idf", "--own", "libmain.a")), {"lwIP"})
        # Two objects of one name: the map does not say which, so both count.
        self.compiled(("main.c.obj", source, header), ("other/main.c.obj", ecc[1]))
        self.assertEqual(set(self.versions("esp_idf", "--own", "libmain.a")), {"lwIP", "micro-ecc"})
        self.compiled(("main.c.obj", source, os.path.join(_ROOT, "src/third_party/other/x.h")))
        self.assertIn("src/third_party/other", self.refused("esp_idf", "--own", "libmain.a"))

    def test_an_object_of_ours_without_its_record_is_refused(self):
        main = "esp-idf/main/libmain.a(main.c.obj)"
        self.link(main)
        self.assertIn("ninja", self.refused("esp_idf", "--own", "libmain.a"))  # it fails: there is no deps.txt
        read_main = ("main.c.obj", os.path.join(_ROOT, "src/main.c"))
        self.compiled(("another.c.obj", read_main[1]))
        self.assertIn(main, self.refused("esp_idf", "--own", "libmain.a"))
        self.compiled(read_main, status="STALE")
        self.assertIn(main, self.refused("esp_idf", "--own", "libmain.a"))
        # An object of another archive's directory is not the one the link took.
        self.compiled(read_main)
        self.link("esp-idf/other/libmain.a(main.c.obj)")
        self.assertIn("esp-idf/other/libmain.a", self.refused("esp_idf", "--own", "libmain.a"))
        # An ESP-IDF image says where its record is, and no other image has one.
        for args in (("esp_idf",), ("optee", "--ninja", self.tmp)):
            with self.subTest(args):
                run = self.run_script("--build", *args)
                self.assertEqual((run.returncode, run.stdout), (2, ""), run.stderr)

    def test_the_tfm_secure_image_lists_the_components_it_links(self):
        newlib, gcc = "libnewlib-arm-none-eabi", "gcc-arm-none-eabi"
        dice = "secure_fw/libtfm_app_rot_partition_tfw_dice.a"
        own = ("--own", "libtfm_app_rot_partition_tfw_dice.a")
        objects = "secure_fw/CMakeFiles/tfm_s.dir"
        inputs = [f"{dice}(tfw_dice.o)", f"{objects}/generated/load_info_tfw_dice.o",
                  f"{objects}/startup_stm32h5xx_s.o", "platform/libplatform_s.a(uart_stdout.o)"]
        self.link(*inputs)
        tag = re.search(r"^TFM_TAG=(\S+)", read("scripts/tfm-pins.sh"), re.M)[1]
        self.assertEqual(self.versions("tfm", *own), {"TF-M": tag})
        # ST's drivers are compiled into every archive that links the platform's, the partition's too.
        self.link(*inputs, f"{dice}(stm32h5xx_hal_hash.o)", "lib/libtfpsacrypto.a(sha256.o)",
                  "lib/ext/qcbor-build/libqcbor.a(ieee754.o)", "lib/libtfm_t_cose_s.a(t_cose_key.o)",
                  "secure_fw/libtfm_psa_rot_partition_fwu.a(bootutil_public.o)",
                  f"{self.tmp}/{newlib}/libc_nano.a(libc_a-memcpy.o)", f"{self.tmp}/{gcc}/libgcc.a(_udivdi3.o)")
        self.assertEqual(self.versions("tfm", *own), {
            **dict.fromkeys(("TF-M", "tf-m/stm32h5-hal", "tf-m/tf-psa-crypto", "tf-m/qcbor", "tf-m/t_cose",
                             "tf-m/mcuboot"), tag),
            "newlib-nano": "9.9-" + newlib, "libgcc-arm-none-eabi": "9.9-" + gcc})
        self.link(f"{self.tmp}/another-libc/libc_nano.a(libc_a-memcpy.o)")
        self.assertIn("is of the package another-libc", self.refused("tfm"))

    def test_a_driver_of_the_vendor_is_named_in_each_archive_and_passes_in_no_other(self):
        with open(_TABLE, encoding="utf-8") as f:
            patterns = [p for e in json.load(f) if "package" not in e for p in e.get("link_tfm", "").split()]
        archives = [p.replace("*", "crypto") for p in patterns if p.endswith(".a")]
        self.assertIn("libplatform_s.a", archives)
        tag = re.search(r"^TFM_TAG=(\S+)", read("scripts/tfm-pins.sh"), re.M)[1]
        for archive in (*archives, "libtfm_app_rot_partition_tfw_dice.a"):
            with self.subTest(archive):
                self.link(f"lib/{archive}(stm32h5xx_hal_hash.o)")
                self.assertEqual(self.versions("tfm", "--own", "libtfm_app_rot_partition_tfw_dice.a"),
                                 {"tf-m/stm32h5-hal": tag})
        other = "lib/libother.a(stm32h5xx_hal_hash.o)"
        self.link("platform/libplatform_s.a(uart_stdout.o)", other)
        self.assertIn(other, self.refused("tfm"))

    def test_a_trusted_application_lists_its_kit(self):
        self.link("/out/ta/tfw_ta.o", "/out/ta/user_ta_header.o", "/kit/lib/libutee.a(tee_api.o)",
                  "/kit/lib/libutils.a(memcpy.o)", "/tools/lib/gcc/libgcc.a(lse-init.o)",
                  # libutee's big-number calls take members of the kit's Mbed TLS.
                  "/kit/lib/libmbedtls.a(bignum.o)")
        release = re.search(r"^OPTEE_RELEASE *:= (\S+)", read("mk/optee.mk"), re.M)[1]
        self.assertEqual(self.versions("optee", "--own", "tfw_*.o"),
                         dict.fromkeys(("OP-TEE", "op-tee/libgcc", "op-tee/mbedtls"), release))

    def test_a_linked_component_with_no_table_entry_fails_the_target(self):
        for build, linked in (("esp_idf", "esp-idf/bt/libbt.a(host.c.obj)"),
                              ("tfm", "lib/libother.a(uart_stdout.o)"), ("optee", "/out/ta/other.o")):
            with self.subTest(build):
                self.link(linked)
                self.assertIn(linked, self.refused(build, "--own", "libmain.a"))

    def test_what_the_link_discarded_is_no_component(self):
        self.link("/out/ta/user_ta_header.o", discarded=["/kit/lib/libmbedtls.a(bignum.o)", "/kit/lib/libother.a(x.o)"])
        self.assertEqual(set(self.versions("optee")), {"OP-TEE"})
        # A link that stopped after it discarded something placed nothing.
        self.link(discarded=["/out/ta/user_ta_header.o"])
        self.assertIn("no record of a link", self.refused("optee"))

    def test_an_input_counts_whatever_its_suffix(self):
        for member in ("bignum.lo", "bignum"):
            with self.subTest(member):
                self.link("/out/ta/user_ta_header.o", f"/kit/lib/libmbedtls.a({member})")
                self.assertEqual(set(self.versions("optee")), {"OP-TEE", "op-tee/mbedtls"})
        for linked in ("/kit/lib/libv.a(driver.lo)", "/kit/lib/libv.a(driver)", "/out/ta/blob.bin", "/out/a b/blob"):
            for inputs in ((linked, "/out/ta/user_ta_header.o"), ("/out/ta/user_ta_header.o", linked)):
                with self.subTest(inputs):
                    self.link(*inputs)
                    self.assertIn(linked, self.refused("optee"))

    def test_the_linkers_own_lines_are_no_inputs(self):
        self.link("/out/ta/user_ta_header.o", lines="""\
                0x08000010                _start
                0x08000020                . = ALIGN (0x10)
 *fill*         0x08000010       0x10
 *fill*         0x08000020       0x10 ffff
 *(.a_pattern*)
                0x08000030        0x4 LONG 0x5
 *(.a_pattern*)
                0x08000034        0x8 QUAD 0x5 (symbol + 0x5)
 .text.stub     0x08000040       0x20 linker stubs
 .gnu.sgstubs_of_a_long_name
                0x08000060       0x20 linker stubs
                0x10000000                PROVIDE (_limit = 0x10000000)
                                         0x2b (size before relaxing)

.an_output_section_of_a_long_name
                0x08000080       0x20 load address 0x20000080

.bss            0x20000000        0x0
 *(.bss*)
                0x00000010                symbol = 0x10
LOAD /kit/lib/libother.a
OUTPUT(ta.elf elf32-littlearm)
""")
        self.assertEqual(set(self.versions("optee")), {"OP-TEE"})

    def test_a_build_without_its_link_record_fails(self):
        self.assertIn("image.map", self.refused("optee"))
        for text in ("", "Linker script and memory map\n",  # nothing linked, and a link that stopped
                     " .text          0x08000000       0x10 /kit/lib/libutee.a(tee_api.o)\n"):
            with self.subTest(text):
                with open(self.map, "w", encoding="ascii") as f:
                    f.write(text)
                self.assertIn("no record of a link", self.refused("optee"))

    def test_the_two_pins_of_esp_idf_are_the_same(self):
        with open(_TABLE, encoding="utf-8") as f:
            entry, = (e for e in json.load(f) if e["name"] == "ESP-IDF")
        pinned = {entry["pin_file"]: "ESP_IDF_VERSION := v1\n", entry["also_pinned"]: "ESP_IDF_VERSION=v1\n"}
        self.assertEqual(set(pinned), {"mk/arch/esp32.mk", "scripts/tool-pins.sh"})
        with mock.patch.object(sbom_firmware, "read", pinned.get):
            self.assertEqual(sbom_firmware.pinned(entry), "v1")
            pinned["scripts/tool-pins.sh"] = "ESP_IDF_VERSION=v2\n"
            with self.assertRaisesRegex(sbom_firmware.Refused, "v1.*v2"):
                sbom_firmware.pinned(entry)


class Table(unittest.TestCase):
    def setUp(self):
        with open(_TABLE, encoding="utf-8") as f:
            self.table = json.load(f)

    def everything(self, status="installed"):
        """The run of sbom_firmware.py --all, with each package in dpkg's status."""
        with tempfile.TemporaryDirectory() as tmp:
            dpkg_query = os.path.join(tmp, "dpkg-query")
            with open(dpkg_query, "w", encoding="ascii") as f:
                f.write(FAKE_DPKG_QUERY % ("", status))
            os.chmod(dpkg_query, 0o755)
            return subprocess.run(
                ["python3", "-B", os.path.join(_HERE, "sbom_firmware.py"), "--all", "--name", "all",
                 "--version", "1", "--source-commit", "0", "--dpkg-query", dpkg_query],
                capture_output=True, text=True, check=False)

    def test_all_lists_every_entry_but_the_go_modules(self):
        run = self.everything()
        self.assertEqual(run.returncode, 0, run.stderr)
        found = {c["name"]: c for c in json.loads(run.stdout)["components"]}
        entries = {e["name"]: e for e in self.table if e.get("sbom") != "sbom-go"}
        self.assertEqual(set(found), set(entries))
        self.assertLess(len(entries), len(self.table))
        self.assertEqual({n: c["scope"] for n, c in found.items()},
                         {n: e.get("scope", "required") for n, e in entries.items()})
        # One of each form of pin: a package, a shell script, a makefile.
        self.assertEqual(found["libgcc-avr"]["version"], "9.9-gcc-avr")
        tag, commit = re.search(r"^TFM_TAG=(\S+)\nTFM_COMMIT=(\S+)", read("scripts/tfm-pins.sh"), re.M).groups()
        self.assertEqual((found["TF-M"]["version"], found["TF-M"]["pedigree"]["commits"]),
                         (tag, [{"uid": commit}]))
        self.assertEqual(found["OP-TEE"]["version"],
                         re.search(r"^OPTEE_RELEASE *:= (\S+)", read("mk/optee.mk"), re.M)[1])
        # An SPDX identifier, an SPDX expression and other words.
        self.assertEqual([found[n]["licenses"] for n in ("Unity", "libgcc-avr", "newlib-nano", "ed25519-donna")],
                         [[{"license": {"id": "MIT"}}],
                          [{"expression": "GPL-3.0-or-later WITH GCC-exception-3.1"}],
                          [{"expression": "LicenseRef-newlib"}],
                          [{"license": {"name": "public domain"}}]])

    def test_all_refuses_a_package_that_is_not_installed(self):
        run = self.everything(status="not-installed")
        self.assertEqual((run.returncode, run.stdout), (1, ""))
        self.assertIn("not-installed", run.stderr)

    def test_every_pin_and_package_has_an_entry(self):
        known = {(e["pin_file"], e[key]) for e in self.table if "pin_file" in e
                 for key in ("version_key", "commit_key") if key in e}
        # mk/arch/esp32.mk pins the same ESP-IDF, and each base's digest is what its tag named.
        known |= {("scripts/tool-pins.sh", key) for key in ("ESP_IDF_VERSION", "BASE_IMAGE", "ESP_BASE_IMAGE")}
        pins = {(path, key) for path in ("scripts/tool-pins.sh", "scripts/tfm-pins.sh",
                                         "mk/optee.mk", "mk/arch/esp32.mk")
                for key in re.findall(r"(?m)^([A-Z]\w*_(?:VERSION|IMAGE|DIGEST|TAG|RELEASE|COMMIT|PIN)) *:?=", read(path))}
        self.assertEqual(pins - known, set())
        packages = {line.partition("#")[0].strip() for line in read("docker/packages.txt").splitlines()} - {""}
        self.assertEqual({e["package"] for e in self.table if "package" in e}, packages)

    def test_a_licence_names_the_file_it_was_read_from(self):
        for e in self.table:
            with self.subTest(e["name"]):
                self.assertEqual("licence" in e, bool(e.get("licence_file")))

    def test_every_vendored_tree_has_an_entry(self):
        trees = {f"{parent}/{e.name}"
                 for parent in ("src/third_party", "third_party", "test/third_party")
                 for e in os.scandir(os.path.join(_ROOT, parent)) if e.is_dir()}
        self.assertEqual({c["tree"] for c in self.table if "tree" in c}, trees)
        for c in self.table:
            # The licence file of a package or a tool is not in the repository.
            for key in ("pin_file", "licence_file") if "tree" in c else ("pin_file",):
                if key in c:
                    self.assertTrue(os.path.isfile(os.path.join(_ROOT, c[key])), c[key])

    def test_no_entry_holds_a_version(self):
        keys = {"name", "tree", "package", "pin_file", "pin_section", "version_key",
                "commit_key", "licence", "licence_file", "scope", "sbom", "also_pinned",
                "link_esp_idf", "link_tfm", "link_optee"}
        for c in self.table:
            with self.subTest(c["name"]):
                self.assertLessEqual(set(c), keys)
                for key, value in c.items():
                    if key != "licence":  # an SPDX identifier holds one
                        self.assertNotRegex(value, r"\d+\.\d+|[0-9a-f]{8,}", key)


if __name__ == "__main__":
    unittest.main()
