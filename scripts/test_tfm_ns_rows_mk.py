#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""make tfm-secure and the board's TFM_NS_ROWS, with stand-in tools (make scripts-test).

The recipe and every script it runs are the real ones, from scripts/tfm-build.sh
to scripts/tfm-ns-sign.sh, and so are make firmware and its size check. The
stand-ins are the programs on PATH and in TFM_WORK's venv: git and CMake, the
Arm tools, and the interpreter TF-M's signing wrapper runs in. TFM_WORK holds
what a TF-M build leaves. The linked "ELF" is the text of its link command, so
a signed image says which objects it was linked from.
"""

import os
import pathlib
import subprocess
import tempfile
import unittest

import test_tfm_build as tfm
import test_tfm_ns_needs as needs

REPO = pathlib.Path(__file__).resolve().parent.parent
BOARD = "stm32h573i-dk"
NO_ROWS = ("mps2-an505", "TFM_PLATFORM=arm/mps2/an521")  # its profile names no TFM_NS_ROWS
SIGNED = "tfw_ns_signed.bin"
HEADER = "signed:"

CODE_START = 0x08088400
DATA_START = 0x20000000
REGION_DEFS = f"""\
#define NS_CODE_START ({CODE_START:#x})
#define NS_CODE_SIZE (0x6F800)
#define NS_DATA_START ({DATA_START:#x})
#define NS_DATA_SIZE (0x40000)
"""
SPE = tfm.SPE_CONFIG + "".join(f'set({kv} CACHE STRING "")\n' for kv in (
    "MCUBOOT_IMAGE_VERSION_NS 0.0.0+0", "MCUBOOT_ALIGN_VAL 1", "BL2_HEADER_SIZE 0x400",
    "MCUBOOT_SECURITY_COUNTER_NS 1", "MCUBOOT_ENC_KEY_LEN 128", "MCUBOOT_S_IMAGE_MIN_VER 0.0.0+0"))

# The output of a link, and of a compile, is its command line.
GCC = """#!/bin/bash
out=
for a in "$@"; do
	case $a in '-###' | -v | -print-prog-name=*) exit 0 ;; esac
done
case $# in 0 | 1) echo 13.2.1; exit 0 ;; esac
while [ $# -gt 0 ]; do [ "$1" != -o ] || out=$2; args+=" $1"; shift; done
[ -n "$out" ] || exit 0
echo "$args" >"${out:?}"
"""


def ihex(address, data):
    """An Intel HEX file of data, at most 16 bytes of it, at address."""
    def record(kind, offset, body):
        raw = bytes([len(body), offset >> 8, offset & 255, kind]) + body
        return ":%s%02X\n" % (raw.hex().upper(), -sum(raw) & 255)
    return record(4, 0, (address >> 16).to_bytes(2, "big")) + record(0, address & 0xFFFF, data) + record(1, 0, b"")


class NsRows(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="tfw-ns-rows-")
        self.addCleanup(tmp.cleanup)
        self.dir = pathlib.Path(tmp.name).resolve()
        self.work = self.dir / "work"
        self.bin = self.dir / "bin"
        self.stub = self.dir / "stub"
        self.tree()
        self.tools()
        self.symbols(dev=False)
        self.sizes()

    def tree(self):
        """What a TF-M build leaves in TFM_WORK."""
        work = str(self.work)
        tfm.write_tfm_manifests(os.path.join(work, "tf-m"))
        tfm.write_signing_keys(work)
        tfm.write_export(work, spe_config=SPE)
        tfm.write_bl2_record(work, ())
        for image in tfm.IMAGES:
            tfm.write(os.path.join(work, "build", "bin", image), "")
        tfm.write(os.path.join(work, "build", "bin", "tfm_s.map"), "Linker script and memory map\n\n"
                  + "".join(f" .text  0x0c000000  0x10 {i}\n" for i in tfm.LINKED))
        (self.work / "tf-m" / ".git").mkdir()
        with open(self.work / "build" / "CMakeCache.txt", "a", encoding="utf-8") as f:
            f.write(f"TFM_PLATFORM:STRING={tfm.PLATFORM}\n")
        api = self.work / "build" / "api_ns"
        (api / "image_signing" / "scripts").mkdir(parents=True)
        tfm.write(str(api / "interface" / "include" / "psa" / "client.h"), "")
        self.target = self.work / "tf-m" / "platform" / "ext" / "target"
        tfm.write(str(self.target / tfm.PLATFORM / "include" / "region_defs.h"), REGION_DEFS)
        for name, text in needs.SOURCES.items():
            self.secure_source(name, text)

    def secure_source(self, name, text):
        tfm.write(str(self.target / "stm" / "common" / "stm32h5xx" / name), text)

    def tools(self):
        venv = self.work / "venv" / "bin"
        hexfile = self.stub / "image.hex"
        tfm.write(str(hexfile), ihex(CODE_START, b"image"))
        for path, body in (
                (self.bin / "git", f'#!/bin/bash\n[ "$3 $4" = "rev-parse HEAD" ] || exit 99\necho {tfm.TFM_COMMIT}\n'),
                (self.bin / "cmake", tfm.OK),
                (self.bin / "cyclonedx", tfm.OK),
                (self.bin / "arm-none-eabi-gcc", GCC),
                (self.bin / "arm-none-eabi-nm", f'#!/bin/bash\ncat "{self.stub}/symbols"\n'),
                (self.bin / "arm-none-eabi-size", '#!/bin/bash\ncase $1 in -A) f=sections ;; *) f=berkeley ;; esac\n'
                                                  f'cat "{self.stub}/$f"\n'),
                (self.bin / "arm-none-eabi-objcopy",
                 f'#!/bin/bash\nin=${{*: -2:1}} out=${{*: -1}}\n[ "$2" != ihex ] || in={hexfile}\ncp "$in" "$out"\n'),
                (venv / "pip", tfm.OK),
                # The signing wrapper's IN and OUT are its last two arguments.
                (venv / "python", '#!/bin/bash\nin=${*: -2:1} out=${*: -1}\n'
                                  f'{{ printf %s "{HEADER}"; cat "$in"; }} >"$out"\n')):
            tfm.write(str(path), body, 0o700)

    def symbols(self, dev):
        """What the secure image holds: a development one its marker too."""
        tfm.write(str(self.stub / "symbols"), "".join(s + "\n" for s in tfm.GOOD_SYMBOLS + [tfm.DEV_MARKER] * dev))

    def sizes(self, flash=100000, ram=40000):
        """What the linked image takes: by default more RAM than the board's
        other images may, and less than its Ethernet image may."""
        tfm.write(str(self.stub / "berkeley"), f"   text    data     bss\n {flash}       0   {ram}\n")
        tfm.write(str(self.stub / "sections"), "x.elf  :\nsection size addr\n"
                  f".text {flash} {CODE_START}\n.bss {ram} {DATA_START}\nTotal {flash + ram}\n")

    def make(self, *args, goal="tfm-secure", board=BOARD):
        env = {k: v for k, v in os.environ.items()
               if k not in ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "IMAGE_VERSION")}
        env["PATH"] = f"{self.bin}{os.pathsep}{env['PATH']}"
        got = subprocess.run(
            ["make", "-j8", "--no-print-directory", goal, f"BOARD={board}", f"TFM_WORK={self.work}",
             f"BUILD_DIR={self.dir / 'build'}", *args],
            cwd=REPO, env=env, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=600)
        return got.returncode, got.stdout + got.stderr

    def signed(self):
        """Every signed non-secure image in TFM_WORK."""
        return sorted(self.work.rglob(SIGNED))

    def linked(self):
        """Every image make firmware linked."""
        return sorted((self.dir / "build").rglob("*.elf"))

    def test_the_dk_builds_and_signs_its_ethernet_row(self):
        for goal, dev in (("tfm-secure", False), ("tfm-secure-dev", True)):
            with self.subTest(goal=goal):
                self.symbols(dev)
                for image in self.signed():
                    image.unlink()
                rc, out = self.make(goal=goal)
                self.assertEqual(rc, 0, out)
                self.assertRegex(out, r"flash +100000 / 131072 .* ram +40000 / 65536 ")
                images = self.signed()
                self.assertEqual(len(images), 1, out)
                image = images[0].read_text()
                self.assertTrue(image.startswith(HEADER))
                # The MAC's driver, and TF-M's clock and DICE client.
                for source in ("hal_eth_mac", "hal_clock_tfm", "dice_client_psa"):
                    self.assertIn(f"/{source}.o", image)

    def test_the_random_words_are_tf_ms_only_in_the_image_it_boots(self):
        rc, out = self.make()
        self.assertEqual(rc, 0, out)
        row = self.signed()[0].read_text()
        plain = self.dir / "plain"
        tfm.write(str(self.stub / "image.hex"), ihex(0x08008000, b"image"))  # tfw-boot's application slot
        rc, out = self.make("ETH_MAC=1", "TFM_NS=0", f"BUILD_DIR={plain}", goal="firmware")
        self.assertEqual(rc, 0, out)
        own = next(plain.rglob("*.elf")).read_text()
        for image, linked, left_out in ((row, ("hal_rng_psa", "tfm_crypto_api"), ("hal_rng",)),
                                        (own, ("hal_rng",), ("hal_rng_psa", "tfm_crypto_api"))):
            with self.subTest(linked=linked):
                self.assertEqual([s for s in linked + left_out if f"/{s}.o" in image], list(linked))

    def test_what_includes_tf_ms_psa_crypto_h_is_compiled_as_its_client(self):
        """Without these TF-M v2.3.1's installed header stops on a file its install leaves out."""
        rc, out = self.make()
        self.assertEqual(rc, 0, out)
        for name in ("hal_rng_psa.o", "tfm_crypto_api.o"):
            compiled = next(self.dir.rglob(name)).read_text()
            for flag in ("-DTFM_PSA_CRYPTO_CLIENT_ONLY", "-DPLATFORM_DEFAULT_CRYPTO_KEYS",
                         '-DTF_PSA_CRYPTO_CONFIG_FILE="mbedtls/tf_psa_crypto_config.h"'):
                self.assertIn(f" {flag} ", compiled, name)

    def test_a_changed_tf_m_link_input_links_the_image_again(self):
        api = self.work / "build" / "api_ns" / "interface"
        inputs = [api / "lib" / "s_veneers.o", self.work / "tfw-ns" / "tfm_crypto_api.o"]
        for path in inputs:
            tfm.write(str(path), "")

        def build():
            rc, out = self.make(
                "ETH_MAC=1", "TFM_NS=1", f"TFM_NS_INCLUDE={api / 'include'}",
                f"TFM_NS_LIBS={' '.join(map(str, inputs))}", f"TFM_NS_CODE_START={CODE_START:#x}",
                "TFM_NS_CODE_SIZE=0x6F800", f"TFM_NS_DATA_START={DATA_START:#x}", "TFM_NS_DATA_SIZE=0x40000",
                goal="firmware")
            self.assertEqual(rc, 0, out)
            return self.linked()[0]

        for changed in inputs:
            with self.subTest(changed=changed.name):
                elf = build()
                linked = elf.read_text()
                elf.write_text("kept")  # until the next link
                self.assertEqual(build().read_text(), "kept")
                newer = elf.stat().st_mtime_ns + 1
                os.utime(changed, ns=(newer, newer))
                self.assertEqual(build().read_text(), linked)

    def test_a_row_over_its_budget_fails_the_target(self):
        for what, size in (("FLASH", {"flash": 131073}), ("RAM", {"ram": 65537})):
            with self.subTest(what):
                self.sizes(**size)
                rc, out = self.make()
                self.assertNotEqual(rc, 0, out)
                self.assertIn(f"{what} BUDGET EXCEEDED for {BOARD}", out)
                self.assertEqual(self.signed(), [])
        with self.subTest("a row before one that fits"):
            # Without the MAC the board's RAM budget is 32768.
            self.sizes()
            rc, out = self.make("TFM_NS_ROWS=I2C=1 ETH_MAC=1")
            self.assertNotEqual(rc, 0, out)
            self.assertIn(f"RAM BUDGET EXCEEDED for {BOARD}", out)
            self.assertEqual(self.signed(), [])

    def test_a_need_not_granted_stops_before_any_row(self):
        kept = needs.BL2_WRITE.replace(";", " | GTZC_CFGR3_ETHERNET_Msk;")
        slower = ("(60U - 1UL) << RCC_PLL1DIVR_PLL1N_Pos", "(50U - 1UL) << RCC_PLL1DIVR_PLL1N_Pos")
        for need, name, old, new in (("eth", needs.BL2, needs.BL2_WRITE, kept),
                                     ("hclk=240000000", needs.SYSTEM, *slower)):
            with self.subTest(need=need):
                source = needs.SOURCES[name]
                self.assertEqual(source.count(old), 1)
                self.secure_source(name, source.replace(old, new))
                rc, out = self.make()
                self.secure_source(name, source)
                self.assertNotEqual(rc, 0, out)
                self.assertIn(f"tfm-ns-needs.py: {need}: ", out)
                self.assertEqual((self.linked(), self.signed()), ([], []))

    def test_a_board_without_rows_builds_none(self):
        board, platform = NO_ROWS
        rc, out = self.make(platform, board=board)
        self.assertEqual(rc, 0, out)
        self.assertIn("secure image: ", out)
        self.assertNotIn("tfm-ns-needs", out)
        self.assertEqual((self.linked(), self.signed()), ([], []))

    def test_a_row_never_replaces_the_bench_image(self):
        other = self.dir / "bench"
        bench = {d / name: f"the bench's {name}" for d in (self.work / "tfw-ns", other)
                 for name in ("tfw_ns.bin", SIGNED)}
        for path, body in bench.items():
            tfm.write(str(path), body)
        for args in ((), (f"TFM_NS_OUT={other}",)):
            with self.subTest(args=args):
                rc, out = self.make(*args)
                self.assertEqual(rc, 0, out)
                self.assertEqual({p: p.read_text() for p in bench}, bench)
                self.assertEqual(len(self.signed()), 2, out)  # the bench's, and the row's


if __name__ == "__main__":
    unittest.main()
