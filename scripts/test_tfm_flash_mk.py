# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# make tfm-image-set and make tfm-flash (row #608 slice 9) against a stub STM32_Programmer_CLI that logs
# every call and keeps what it is given in a directory: the refusals (no record, TZEN off in the
# record or not shown, a set that is not one build, a release set with TF-M's dummy provisioning data, a BL2
# that programs option bytes on its first boot, a
# secure boot address in the record that is not BL2's), the
# addresses from TF-M's flash_layout.h, and no option-byte, RDP, erase or OTP command on any path. No
# board, no probe.
import json
import os
import re
import runpy
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
BOARD = "stm32h573i-dk"
PROBE = "TESTPROBE"
DEVICEID = "c3" * 64
FLASH_TOTAL = 2097152

STUB = """#!/bin/sh
echo "$*" >> "$STUB_LOG"
while [ $# -gt 0 ]; do
  case "$1" in
    -d) echo "STUB WRITE $3"
        cp "$2" "$STUB_MEM/$3"
        if [ -n "${STUB_SWAP:-}" ]; then
          printf OTHER > "$STUB_SWAP/s.bin"
          (cd "$STUB_SWAP" && sha256sum bl2.bin s.bin ns.bin layout.env > images.sha256)
        fi
        shift 3;;
    -u) cp "$STUB_MEM/$2" "$4"; shift 4;;
    *) shift;;
  esac
done
"""

# TF-M v2.3.1's stm/stm32h573i_dk offsets, as flash_layout.h computes them: MCUboot's scratch area at
# offset 0 (0xC000), BL2's NV counters, BL2 at 0x10000 (0x18000), then the counters, PS and ITS, the
# secure primary slot at 0x38000 (0x50000) and the non-secure one after it. BL2 is not at offset 0: the
# board's secure boot address (SECBOOTADD) must be BL2's, 0x0C010000 (docs/plans/608.md, slice 9).
LAYOUT = """#define FLASH_AREA_SCRATCH_OFFSET (0x0)
#define FLASH_AREA_SCRATCH_SIZE (0xC000)
#define FLASH_AREA_BL2_OFFSET (FLASH_AREA_SCRATCH_SIZE + 0x4000)
#define FLASH_AREA_BL2_SIZE (0x18000)
#define FLASH_AREA_0_OFFSET (FLASH_AREA_BL2_OFFSET + FLASH_AREA_BL2_SIZE + 0x10000)
#ifdef BL2
#define FLASH_AREA_1_OFFSET (FLASH_AREA_0_OFFSET + 0x50000U)
#endif
"""
PIN_LAYOUT = ["BL2_AT=0x0C010000", "S_AT=0x0C038000", "NS_AT=0x08088000"]

# The platform's boot_hal_cfg.h, its HAL include and all: TF-M v2.3.1's defines TFM_DEV_MODE, and with it
# TFM_ENABLE_SET_OB, so a BL2 built from it as it stands programs the secure watermarks, WRP and HDP itself on
# its first boot (low_level_security.c, LL_SECU_CheckStaticProtections). CFG_NO_SET_OB is the same file without
# it, as scripts/tfm-build.sh's build of this board leaves it (scripts/test_tfm_build.py).
CFG_SET_OB = """#include "stm32h5xx_hal.h"
#define TFM_DEV_MODE
#define TFM_WRP_PROTECT_ENABLE
#ifdef TFM_DEV_MODE
#define TFM_ENABLE_SET_OB
#endif
"""
CFG_NO_SET_OB = CFG_SET_OB.replace("#define TFM_DEV_MODE\n", "").replace("#define TFM_WRP_PROTECT_ENABLE\n", "")
# The two switches that make BL2 start only with WRP and HDP on its own pages.
PROTECT = ("TFM_WRP_PROTECT_ENABLE", "TFM_HDP_PROTECT_ENABLE")
CFG_PROTECTED = CFG_NO_SET_OB + "".join(f"#define {m}\n" for m in PROTECT)
DEV_BL2 = "DEVELOPMENT BL2 (BL2_PROTECTED=0)"
# A boot_hal_cfg.h whose flag the build's own defines switch: only the compile command of the file that
# uses it (the build's compile_commands.json) can tell whether the packaged BL2 programs option bytes.
CFG_BY_BUILD_FLAG = """#include "stm32h5xx_hal.h"
#ifdef TFW_TEST_BUILD_SETS_OB
#define TFM_ENABLE_SET_OB
#endif
"""
CFG_UNLESS_BUILD_FLAG = CFG_BY_BUILD_FLAG.replace("#ifdef", "#ifndef")
# TF-M v2.3.1's user of the flag sits in the platform family's common directory, not in the board's.
SETOB_USER = """#include "boot_hal_cfg.h"
#ifdef TFM_ENABLE_SET_OB
int set_ob;
#endif
#ifdef TFM_WRP_PROTECT_ENABLE
int wrp;
#endif
#ifdef TFM_HDP_PROTECT_ENABLE
int hdp;
#endif
"""

# Words that would make a programmer call an option-byte, protection, erase, OTP or key operation.
FORBIDDEN = re.compile(r"(^|\s)(-ob|-e|-rdp|-otp|-lockRDP\w*|-wdbg|-sl)(\s|=|$)|\bob\b|\brdp\b|\btzen\b|\bwatermark|\botp\b|\bfuse",
                       re.IGNORECASE)


class TfmFlashTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="tfm-flash-test-"))
        self.bin = self.tmp / "bin"
        self.mem = self.tmp / "mem"
        self.rec = self.tmp / "records"
        self.work = self.tmp / "tfm"
        self.log = self.tmp / "stub.log"
        for d in (self.bin, self.mem, self.rec, self.work / "build" / "bin"):
            d.mkdir(parents=True)
        tool = self.bin / "STM32_Programmer_CLI"
        tool.write_text(STUB)
        tool.chmod(0o755)
        self.log.write_text("")
        key = self.tmp / "signing.pem"
        subprocess.run(["openssl", "genpkey", "-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256",
                        "-out", str(key)], check=True, capture_output=True)
        (self.work / "build" / "CMakeCache.txt").write_text(
            f"MCUBOOT_IMAGE_NUMBER:STRING=2\nMCUBOOT_KEY_S:FILEPATH={key}\n")
        inc = self.work / "tf-m" / "platform" / "ext" / "target" / "stm" / "stm32h573i_dk" / "include"
        inc.mkdir(parents=True)
        (inc / "flash_layout.h").write_text(LAYOUT)
        (inc / "boot_hal_cfg.h").write_text(CFG_NO_SET_OB)
        self.inc = inc
        self.hal = self.tmp / "hal"
        self.hal.mkdir()
        (self.hal / "stm32h5xx_hal.h").write_text("")
        bl2 = self.work / "tf-m" / "platform" / "ext" / "target" / "stm" / "common" / "stm32h5xx" / "bl2"
        bl2.mkdir(parents=True)
        self.setob_user = bl2 / "low_level_security.c"
        self.setob_user.write_text(SETOB_USER)
        (bl2 / "other.c").write_text("int other;\n")
        self.compile_db()
        (self.work / "build" / "bin" / "bl2.bin").write_bytes(b"BL2" * 100)
        (self.work / "build" / "bin" / "tfm_s_signed.bin").write_bytes(b"SEC" * 100)
        self.ns = self.tmp / "ns_signed.bin"
        self.ns.write_bytes(b"NSF" * 100)

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def compile_db(self, *defines, user=True):
        # The build's record of how it compiled each file, as CMAKE_EXPORT_COMPILE_COMMANDS leaves it.
        build = self.work / "build"
        entries = []
        for src in ([self.setob_user] if user else []) + [self.setob_user.parent / "other.c"]:
            entries.append({"directory": str(build), "file": str(src), "output": f"{src.stem}.o",
                            "arguments": ["cc", *defines, "-DBL2", f"-I{self.inc}", f"-I{self.hal}", "-MD", "-MF",
                                          f"{src.stem}.d", "-o", f"{src.stem}.o", "-c", str(src)]})
        (build / "compile_commands.json").write_text(json.dumps(entries))

    def make(self, target, *args, dry=False, env_extra=None):
        env = dict(os.environ, **(env_extra or {}), PATH=f"{self.bin}:{os.environ['PATH']}", STUB_LOG=str(self.log), STUB_MEM=str(self.mem))
        cmd = ["make", "-s", "--no-print-directory"] + (["-n"] if dry else []) + [
            f"BOARD={BOARD}", f"TFM_WORK={self.work}", f"CM_RECORD_DIR={self.rec}", target, *args]
        r = subprocess.run(cmd, cwd=REPO, env=env, capture_output=True, text=True, timeout=120)
        return r.returncode, r.stdout + r.stderr

    def record(self, tzen, boot="0x0C0100C3"):
        # boot is SECBOOTR_CUR: the pinned BL2's address, the boot lock open, unless the case gives another.
        self.write_record(f"   USER_SECURE Option Bytes:\n     TZEN         : {tzen} (Trust zone)\n"
                          f"SECBOOTR_CUR : {boot}\n")

    def write_record(self, option_bytes):
        f = self.rec / f"{BOARD}-{PROBE}-20260101T000000Z.flash.bin"
        f.write_bytes(b"\xff" * FLASH_TOTAL)
        subprocess.run(f"sha256sum {f} > {f}.sha256", shell=True, check=True)
        (self.rec / f"{BOARD}-{PROBE}-20260101T000000Z.optionbytes.txt").write_text(option_bytes)

    def record_command(self, tool="stm32cubeprog"):
        return f"make board-record BOARD={BOARD} CM_FLASH_TOOL={tool} CM_PROBE_SERIAL={PROBE} CM_RECORD_DIR={self.rec}\n"

    def page_section(self, out, step):
        """The board page's bench section, which the refusal out names with its step."""
        self.assertIn(f"docs/boards/{BOARD}.md, TF-M bench run, step {step}", out)
        return (REPO / "docs" / "boards" / f"{BOARD}.md").read_text().split("\n## TF-M bench run")[1].split("\n## ")[0]

    def image_set(self):
        rc, out = self.make("tfm-image-set", f"TFM_NS_IMAGE={self.ns}")
        self.assertEqual(rc, 0, out)

    def flash(self):
        return self.make("tfm-flash", f"CM_PROBE_SERIAL={PROBE}")

    def calls(self):
        return [line for line in self.log.read_text().splitlines() if line]

    def test_image_set_needs_ns_image(self):
        rc, out = self.make("tfm-image-set")
        self.assertNotEqual(rc, 0)
        self.assertIn("REFUSED", out)

    def test_a_release_set_with_dummy_provisioning_data_is_refused(self):
        dummy = runpy.run_path(str(REPO / "scripts" / "tfm-dummy-data.py"))["DUMMY"]
        self.image_set()
        kept = (self.work / "flash" / "images.sha256").read_text()
        for name in ("bl2.bin", "tfm_s_signed.bin"):
            image = self.work / "build" / "bin" / name
            clean = image.read_bytes()
            for what, value in dummy.items():
                with self.subTest(image=name, holds=what):
                    image.write_bytes(clean + value)
                    self.ns.touch()
                    rc, out = self.make("tfm-image-set", f"TFM_NS_IMAGE={self.ns}")
                    self.assertNotEqual(rc, 0)
                    self.assertIn(f"{image} holds {what}\n", out)
                    self.assertIn("tfm-image-set: REFUSED.", out)
                    self.assertEqual((self.work / "flash" / "images.sha256").read_text(), kept)
            image.write_bytes(clean)

    def test_a_development_set_says_so(self):
        # make tfm-secure-dev's secure image carries its marker, and its BL2 the dummy data it runs on.
        dummy = runpy.run_path(str(REPO / "scripts" / "tfm-dummy-data.py"))["DUMMY"]
        build = self.work / "build" / "bin"
        (build / "bl2.bin").write_bytes(b"".join(dummy.values()))
        (build / "tfm_s_signed.bin").write_bytes(b"SEC\0tfw-dice-dev-inputs\0")
        self.ns.touch()
        rc, out = self.make("tfm-image-set", f"TFM_NS_IMAGE={self.ns}")
        self.assertEqual(rc, 0, out)
        self.assertIn("tfm-image-set: DEVELOPMENT SET", out)

    def test_layout_addresses(self):
        self.image_set()
        env = (self.work / "flash" / "layout.env").read_text()
        self.assertEqual(env.split(), PIN_LAYOUT + ["BL2_SETS_OB=0", "BL2_PROTECTED=0"])

    def test_bl2_is_not_at_the_start_of_flash(self):
        # The board starts at SECBOOTADD; at the pin BL2 is linked for 0x0C010000, behind the scratch area, and
        # checks that SECBOOTADD is its own address. Nothing here moves it or writes SECBOOTADD.
        rc, out = self.make("tfm-layout", "TFM_BL2_SETS_OB=0")
        self.assertEqual(rc, 0, out)
        self.assertNotIn("BL2_AT=0x0C000000", out.split())
        self.assertIn("BL2_AT=0x0C010000", out.split())

    def test_layout_target_runs_the_checked_layout(self):
        rc, out = self.make("tfm-layout", dry=True)
        self.assertEqual(rc, 0, out)
        self.assertIn(f'scripts/tfm-flash-layout.sh "stm/stm32h573i_dk" "{self.work}" 0x0C000000 0x08000000', out)
        self.assertIn(f"scripts/tfm-layout-check.sh 0x0C000000 0x08000000 {FLASH_TOTAL}", out)
        rc, out = self.make("tfm-layout", "TFM_BL2_SETS_OB=0")
        self.assertEqual(rc, 0, out)
        self.assertEqual(out.split(), PIN_LAYOUT + ["BL2_SETS_OB=0", "BL2_PROTECTED=0"])

    def test_layout_reads_whether_bl2_sets_option_bytes(self):
        (self.inc / "boot_hal_cfg.h").write_text(CFG_SET_OB)
        rc, out = self.make("tfm-layout", "TFM_BL2_SETS_OB=1")
        self.assertEqual(rc, 0, out)
        self.assertEqual(out.split(), PIN_LAYOUT + ["BL2_SETS_OB=1", "BL2_PROTECTED=0"])

    def layout_sets_ob(self):
        rc, out = self.make("tfm-layout", "TFM_BL2_SETS_OB=")
        self.assertEqual(rc, 0, out)
        return [w for w in out.split() if w.startswith("BL2_SETS_OB=")]

    def test_layout_takes_the_flag_from_the_build_flags(self):
        # The header's #ifdef is switched by a define only the build passes: the answer follows the build's
        # compile command of the flag's user, in both directions, never a preprocessing with -DBL2 alone.
        for cfg, defines, want in ((CFG_BY_BUILD_FLAG, ("-DTFW_TEST_BUILD_SETS_OB",), "1"),
                                   (CFG_BY_BUILD_FLAG, (), "0"),
                                   (CFG_UNLESS_BUILD_FLAG, ("-DTFW_TEST_BUILD_SETS_OB",), "0"),
                                   (CFG_UNLESS_BUILD_FLAG, (), "1")):
            with self.subTest(cfg=cfg.splitlines()[1], defines=defines):
                (self.inc / "boot_hal_cfg.h").write_text(cfg)
                self.compile_db(*defines)
                self.assertEqual(self.layout_sets_ob(), ["BL2_SETS_OB=" + want])

    def test_layout_without_a_build_record_answers_1(self):
        # No compile_commands.json, or none for the flag's user: the configuration is unknown, so 1 (refuse).
        (self.work / "build" / "compile_commands.json").unlink()
        self.assertEqual(self.layout_sets_ob(), ["BL2_SETS_OB=1"])
        self.compile_db(user=False)
        self.assertEqual(self.layout_sets_ob(), ["BL2_SETS_OB=1"])

    def test_layout_says_whether_bl2_wants_wrp_and_hdp(self):
        # 1 only with both switches; one alone, neither, and a build that left no record for them are 0.
        def protected():
            rc, out = self.make("tfm-layout", "TFM_BL2_SETS_OB=")
            self.assertEqual(rc, 0, out)
            return [w for w in out.split() if w.startswith("BL2_PROTECTED=")], out
        for cfg, want in ((CFG_PROTECTED, "1"), (CFG_NO_SET_OB, "0"),
                          *((CFG_PROTECTED.replace(f"#define {m}\n", ""), "0") for m in PROTECT)):
            with self.subTest(cfg=cfg):
                (self.inc / "boot_hal_cfg.h").write_text(cfg)
                self.assertEqual(protected()[0], ["BL2_PROTECTED=" + want])
        (self.inc / "boot_hal_cfg.h").write_text(CFG_PROTECTED)
        self.compile_db(user=False)
        got, out = protected()
        self.assertEqual(got, ["BL2_PROTECTED=0"])
        self.assertIn("the configuration is unknown, answered 0", out)
        (self.work / "build" / "compile_commands.json").unlink()
        self.assertEqual(protected()[0], ["BL2_PROTECTED=0"])

    def test_the_set_and_the_flash_name_a_development_bl2(self):
        # Printed before the first write, and only for a BL2 without the protections; the flash goes on.
        for cfg, dev in ((CFG_NO_SET_OB, True), (CFG_PROTECTED, False)):
            with self.subTest(development=dev):
                (self.inc / "boot_hal_cfg.h").write_text(cfg)
                rc, out = self.make("tfm-image-set", f"TFM_NS_IMAGE={self.ns}")
                self.assertEqual(rc, 0, out)
                self.assertEqual(out.count(DEV_BL2), int(dev), out)
                self.record("0xB4")
                rc, out = self.flash()
                self.assertEqual(rc, 0, out)
                self.assertEqual(out.count(DEV_BL2), int(dev), out)
                if dev:
                    self.assertLess(out.index(DEV_BL2), out.index("STUB WRITE"))

    def test_layout_compares_the_expected_value(self):
        # The board's profile.mk states what its build answers for BL2_SETS_OB (0): equal passes, different fails, the
        # output's format unchanged either way; a board that states none passes with a note on stderr.
        r = subprocess.run(["make", "-s", "--no-print-directory", f"BOARD={BOARD}", f"TFM_WORK={self.work}",
                            "tfm-layout"], cwd=REPO, capture_output=True, text=True, timeout=120)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(r.stdout.split(), PIN_LAYOUT + ["BL2_SETS_OB=0", "BL2_PROTECTED=0"])
        rc, out = self.make("tfm-layout", "TFM_BL2_SETS_OB=1")
        self.assertNotEqual(rc, 0)
        self.assertIn("expects TFM_BL2_SETS_OB=1", out)
        (self.inc / "boot_hal_cfg.h").write_text(CFG_SET_OB)
        rc, out = self.make("tfm-layout")
        self.assertNotEqual(rc, 0)
        self.assertIn("expects TFM_BL2_SETS_OB=0", out)
        r = subprocess.run(["make", "-s", "--no-print-directory", f"BOARD={BOARD}", f"TFM_WORK={self.work}",
                            "TFM_BL2_SETS_OB=", "tfm-layout"], cwd=REPO, capture_output=True, text=True, timeout=120)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(r.stdout.split(), PIN_LAYOUT + ["BL2_SETS_OB=1", "BL2_PROTECTED=0"])
        self.assertIn("states no TFM_BL2_SETS_OB", r.stderr)

    def test_profile_states_the_pinned_value(self):
        # scripts/tfm-build.sh builds the stm32h573i_dk BL2 to program no option byte; CI's tfm-secure job runs make
        # tfm-layout on that build, so a build that answers otherwise fails there.
        profile = (REPO / "boards" / BOARD / "profile.mk").read_text()
        self.assertRegex(profile, r"(?m)^TFM_BL2_SETS_OB\s*:=\s*0\s*$")

    def test_layout_without_boot_hal_cfg_fails(self):
        (self.inc / "boot_hal_cfg.h").unlink()
        rc, out = self.make("tfm-layout")
        self.assertNotEqual(rc, 0)
        self.assertIn("0 boot_hal_cfg.h under", out)

    def test_layout_missing_macro_fails(self):
        inc = self.work / "tf-m" / "platform" / "ext" / "target" / "stm" / "stm32h573i_dk" / "include"
        (inc / "flash_layout.h").write_text(LAYOUT.replace("FLASH_AREA_1_OFFSET", "FLASH_AREA_NS_OFFSET"))
        rc, out = self.make("tfm-layout")
        self.assertNotEqual(rc, 0)
        self.assertIn("does not define FLASH_AREA_1_OFFSET", out)

    def test_refuses_without_record(self):
        self.image_set()
        rc, out = self.flash()
        self.assertNotEqual(rc, 0)
        self.assertIn("REFUSED. No whole factory record", out)
        self.assertEqual(self.calls(), [])

    def test_refuses_tzen_off(self):
        self.image_set()
        self.record("0xC3")
        rc, out = self.flash()
        self.assertNotEqual(rc, 0)
        self.assertIn("does not show TZEN 0xB4", out)
        self.assertIn("A lane may set it on this development board (company ruling 1881)", out)
        self.assertNotIn("owner", out)
        # The page and the step it names are the ones that say how.
        self.assertIn("\n2. **TZEN", self.page_section(out, 2))
        # The new record is taken with the tool this flash reads it by, into the directory it reads.
        self.assertIn(self.record_command(), out)
        self.assertEqual(self.calls(), [])

    def test_an_unknown_tzen_asks_for_a_new_record(self):
        # No value, one that is neither on nor off, or two: nothing says TZEN is off, so nobody is sent to set it.
        self.image_set()
        boot = "SECBOOTR_CUR : 0x0C0100C3\n"
        for text in (boot, "", "TZEN : \n" + boot, "TZEN : 0x00\n" + boot, "TZEN : 0xB45\n" + boot,
                     "TZEN : 0xC3\nTZEN : 0xB4\n" + boot, None):
            with self.subTest(record=text):
                self.write_record(text or "")
                if text is None:
                    next(self.rec.glob("*.optionbytes.txt")).unlink()
                rc, out = self.flash()
                self.assertNotEqual(rc, 0)
                self.assertIn("REFUSED", out)
                self.assertIn("the board's state is unknown. Take a new record, which only reads the board", out)
                self.assertIn(self.record_command(), out)
                self.assertNotIn("step 2", out)
                self.assertNotIn("may set it", out)
                self.assertEqual(self.calls(), [])

    def test_the_record_command_names_the_build_directorys_records(self):
        # CM_RECORD_DIR left alone follows BUILD_DIR, and the refusal prints where that leads.
        self.rec = self.tmp / "out" / "records"
        self.rec.mkdir(parents=True)
        self.record("0xC3")
        env = dict(os.environ, PATH=f"{self.bin}:{os.environ['PATH']}", STUB_LOG=str(self.log), STUB_MEM=str(self.mem))
        r = subprocess.run(["make", "-s", "--no-print-directory", f"BOARD={BOARD}", f"TFM_WORK={self.work}",
                            f"BUILD_DIR={self.tmp / 'out'}", "tfm-flash", f"CM_PROBE_SERIAL={PROBE}"],
                           cwd=REPO, env=env, capture_output=True, text=True, timeout=120)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn(self.record_command(), r.stderr)

    def test_refuses_a_boot_address_that_is_not_bl2s(self):
        self.image_set()
        needed = "at 0x0C010000 it needs 0x0C0100xx (SECBOOTADD 0xC0100)"
        # The delivered board's, and one bit off at each end of SECBOOTADD.
        for boot in ("0x0C0000C3", "0x0C0101C3", "0x8C0100C3"):
            with self.subTest(boot=boot):
                self.record("0xB4", boot)
                rc, out = self.flash()
                self.assertNotEqual(rc, 0)
                self.assertIn(f"shows SECBOOTR_CUR {boot}, so the board does not start this set's BL2: {needed}", out)
                self.assertIn("SECBOOTADD", self.page_section(out, 2))
                self.assertIn(self.record_command(), out)
                self.assertEqual(self.calls(), [])
        # Not shown: only a new record is asked for, with the tool whose record has the line.
        tzen = "TZEN : 0xB4\n"
        for text, read in ((tzen, ""), (tzen + "SECBOOTR_CUR : \n", ""), (tzen + "SECBOOTR_CUR : 0x0C01\n", "0x0C01"),
                           (tzen + "SECBOOTR_CUR : unread\n", "unread"),
                           (tzen + "SECBOOTR_CUR : 0x0C0100C3\nSECBOOTR_CUR : 0x0C0000C3\n", "0x0C0100C3\n0x0C0000C3")):
            with self.subTest(record=text):
                self.write_record(text)
                rc, out = self.flash()
                self.assertNotEqual(rc, 0)
                self.assertIn(f"gives no single readable SECBOOTR_CUR (read: '{read}')", out)
                self.assertIn("needs 0x0C0100xx (SECBOOTADD 0xC0100)", out)
                self.assertIn(self.record_command("pyocd"), out)
                self.assertEqual(self.calls(), [])
        # The low byte is the boot lock, open or not, and is not compared.
        for boot in ("0x0C0100C3", "0x0C0100B4"):
            with self.subTest(boot=boot):
                self.record("0xB4", boot)
                rc, out = self.flash()
                self.assertEqual(rc, 0, out)

    def test_refuses_mixed_set(self):
        self.image_set()
        self.record("0xB4")
        (self.work / "flash" / "ns.bin").write_bytes(b"OTHER" * 10)
        rc, out = self.flash()
        self.assertNotEqual(rc, 0)
        self.assertIn("is not one build", out)
        self.assertIn(f"Run make tfm-image-set BOARD={BOARD} TFM_WORK={self.work}\n", out)
        self.assertEqual(self.calls(), [])

    def test_refuses_without_set(self):
        self.record("0xB4")
        rc, out = self.flash()
        self.assertNotEqual(rc, 0)
        self.assertIn("is not one build", out)
        self.assertEqual(self.calls(), [])

    def test_writes_the_set_at_the_layout(self):
        self.image_set()
        self.record("0xB4")
        rc, out = self.flash()
        self.assertEqual(rc, 0, out)
        writes = [c.split()[-3:-1] for c in self.calls() if " -d " in c]
        self.assertEqual([(Path(f).name, at) for f, at in writes],
                         [("bl2.bin", "0x0C010000"), ("s.bin", "0x0C038000"), ("ns.bin", "0x08088000")])
        # Written from the run's own copy of the set, never from TFM_SET_DIR, and the copy is gone afterwards.
        run = {Path(f).parent for f, _ in writes}
        self.assertEqual(len(run), 1)
        run = run.pop()
        self.assertNotEqual(run, self.work / "flash")
        self.assertFalse(run.exists())
        self.assertEqual((self.mem / "0x0C010000").read_bytes(), b"BL2" * 100)
        self.assertEqual(sum(" -u " in c for c in self.calls()), 3)
        for c in self.calls():
            self.assertNotRegex(c, FORBIDDEN)

    def test_no_option_byte_command_in_any_path(self):
        self.image_set()
        self.record("0xB4")
        outs = [self.make(t, f"CM_PROBE_SERIAL={PROBE}", f"TFM_NS_IMAGE={self.ns}", dry=True)[1]
                for t in ("tfm-image-set", "tfm-flash")]
        self.flash()
        calls = self.calls()
        for out in outs:
            calls += re.findall(r"STM32_Programmer_CLI[^;|&\n]*", out)
        self.assertTrue(any(" -d " in c for c in calls))
        for c in calls:
            self.assertNotRegex(c, FORBIDDEN)

    def test_refuses_a_bl2_that_sets_option_bytes(self):
        (self.inc / "boot_hal_cfg.h").write_text(CFG_SET_OB)
        self.image_set()
        self.record("0xB4")
        rc, out = self.flash()
        self.assertNotEqual(rc, 0)
        self.assertIn("REFUSED. This set's BL2 programs option bytes on its first boot", out)
        self.assertIn(f"make tfm-secure-dev BOARD={BOARD} TFM_WORK={self.work} builds a BL2 that programs none", out)
        self.assertEqual(self.calls(), [])

    def test_refuses_a_set_without_the_option_byte_line(self):
        self.image_set()
        self.record("0xB4")
        env = self.work / "flash" / "layout.env"
        env.write_text("\n".join([*PIN_LAYOUT, "BL2_PROTECTED=0"]) + "\n")
        subprocess.run("sha256sum bl2.bin s.bin ns.bin layout.env > images.sha256", shell=True, check=True,
                       cwd=self.work / "flash")
        rc, out = self.flash()
        self.assertNotEqual(rc, 0)
        self.assertIn("programs option bytes on its first boot", out)
        self.assertIn(f"Run make tfm-image-set BOARD={BOARD} TFM_WORK={self.work}\n", out)
        self.assertEqual(self.calls(), [])

    def rewrite_set(self, layout, names="bl2.bin s.bin ns.bin layout.env"):
        flash = self.work / "flash"
        (flash / "layout.env").write_text(layout)
        subprocess.run(f"sha256sum {names} > images.sha256", shell=True, check=True, cwd=flash)

    def test_layout_fields_never_come_from_the_environment(self):
        # An older set whose layout.env lacks a field: neither the caller's environment nor a make command-line
        # variable of that name fills it in.
        self.image_set()
        self.record("0xB4")
        full = dict(kv.split("=") for kv in [*PIN_LAYOUT, "BL2_SETS_OB=0", "BL2_PROTECTED=0"])
        for name, val in full.items():
            text = "".join(f"{k}={v}\n" for k, v in full.items() if k != name)
            self.rewrite_set(text)
            for how in ("env", "make"):
                with self.subTest(missing=name, via=how):
                    if how == "env":
                        rc, out = self.make("tfm-flash", f"CM_PROBE_SERIAL={PROBE}", env_extra={name: val})
                    else:
                        rc, out = self.make("tfm-flash", f"CM_PROBE_SERIAL={PROBE}", f"{name}={val}")
                    self.assertNotEqual(rc, 0, out)
                    self.assertIn("REFUSED", out)
                    self.assertEqual(self.calls(), [])

    def test_refuses_a_layout_the_check_refuses(self):
        # layout.env goes through scripts/tfm-layout-check.sh: an address outside the flash, a field given
        # twice or a stray line stops the flash.
        self.image_set()
        self.record("0xB4")
        good = "\n".join(PIN_LAYOUT) + "\nBL2_SETS_OB=0\nBL2_PROTECTED=0\n"
        for bad in (good.replace("NS_AT=0x08088000", "NS_AT=0x08200000"), good + "BL2_SETS_OB=0\n",
                    good + "BL2_SETS_OB=1\n", good + "BL2_PROTECTED=1\n",
                    good.replace("BL2_PROTECTED=0\n", ""), good + "stray line\n"):
            with self.subTest(layout=bad):
                self.rewrite_set(bad)
                rc, out = self.flash()
                self.assertNotEqual(rc, 0, out)
                self.assertIn("REFUSED", out)
                self.assertEqual(self.calls(), [])

    def test_refuses_a_list_without_layout_env(self):
        self.image_set()
        self.record("0xB4")
        self.rewrite_set("\n".join(PIN_LAYOUT) + "\nBL2_SETS_OB=0\nBL2_PROTECTED=0\n", names="bl2.bin s.bin ns.bin")
        rc, out = self.flash()
        self.assertNotEqual(rc, 0, out)
        self.assertIn("images.sha256 does not cover layout.env", out)
        self.assertEqual(self.calls(), [])

    def test_a_set_replaced_during_the_flash_is_not_mixed_in(self):
        # Another tfm-image-set replaces TFM_SET_DIR (images and list) after the first write: the rest of this
        # run writes and reads back its own checked copy, never the new files.
        self.image_set()
        self.record("0xB4")
        rc, out = self.make("tfm-flash", f"CM_PROBE_SERIAL={PROBE}", env_extra={"STUB_SWAP": str(self.work / "flash")})
        self.assertEqual(rc, 0, out)
        self.assertEqual((self.mem / "0x0C038000").read_bytes(), b"SEC" * 100)
        self.assertEqual((self.mem / "0x08088000").read_bytes(), b"NSF" * 100)

    def test_a_stated_0_never_lets_a_1_through(self):
        (self.inc / "boot_hal_cfg.h").write_text(CFG_SET_OB)
        self.image_set()
        self.record("0xB4")
        rc, out = self.make("tfm-flash", f"CM_PROBE_SERIAL={PROBE}", "TFM_BL2_SETS_OB=0")
        self.assertNotEqual(rc, 0)
        self.assertIn("REFUSED. This set's BL2 programs option bytes on its first boot", out)
        self.assertEqual(self.calls(), [])

    def test_probe_args_naming_option_bytes_refused(self):
        self.image_set()
        self.record("0xB4")
        rc, out = self.make("tfm-flash", f"CM_PROBE_SERIAL={PROBE}", "CM_PROBE_ARGS=-ob")
        self.assertNotEqual(rc, 0)
        self.assertIn("REFUSED", out)
        self.assertEqual(self.calls(), [])



class TfmLayoutCheck(unittest.TestCase):
    GOOD = "BL2_AT=0x0C010000\nS_AT=0x0C038000\nNS_AT=0x08088000\nBL2_SETS_OB=0\nBL2_PROTECTED=0\n"

    def check(self, text, env=None):
        r = subprocess.run(["scripts/tfm-layout-check.sh", "0x0C000000", "0x08000000", str(FLASH_TOTAL)], cwd=REPO,
                           input=text, capture_output=True, text=True, timeout=60, env=dict(os.environ, **(env or {})))
        return r.returncode, r.stdout, r.stderr

    def test_the_environment_does_not_change_the_result(self):
        # A caller's variable neither fills in a missing field nor makes a single one "given twice".
        for var, field in (("sets_ob", "BL2_SETS_OB"), ("protected", "BL2_PROTECTED")):
            for val in ("0", "1"):
                with self.subTest(var=var, value=val):
                    rc, _, err = self.check(self.GOOD.replace(field + "=0\n", ""), env={var: val})
                    self.assertNotEqual(rc, 0)
                    self.assertIn("no " + field, err)
                    rc, out, err = self.check(self.GOOD, env={var: val})
                    self.assertEqual(rc, 0, err)
                    self.assertEqual(out, self.GOOD)

    def test_passes_a_good_layout_through(self):
        rc, out, err = self.check(self.GOOD)
        self.assertEqual(rc, 0, err)
        self.assertEqual(out, self.GOOD)

    def test_reads_a_last_line_without_a_newline(self):
        rc, out, err = self.check(self.GOOD.removesuffix("\n"))
        self.assertEqual(rc, 0, err)
        self.assertEqual(out, self.GOOD)
        for last, why in (("BL2_PROTECTED=0", "BL2_PROTECTED given twice"), ("stray line", "unexpected line: stray line")):
            with self.subTest(last=last):
                rc, _, err = self.check(self.GOOD + last)
                self.assertNotEqual(rc, 0)
                self.assertIn(why, err)

    def test_refuses_a_missing_address(self):
        rc, _, err = self.check("BL2_AT=0x0C010000\nNS_AT=0x08088000\nBL2_SETS_OB=0\nBL2_PROTECTED=0\n")
        self.assertNotEqual(rc, 0)
        self.assertIn("no S_AT", err)

    def test_refuses_a_missing_or_bad_bl2_line(self):
        for field in ("BL2_SETS_OB", "BL2_PROTECTED"):
            line = field + "=0"
            with self.subTest(field=field):
                rc, _, err = self.check(self.GOOD.replace(line + "\n", ""))
                self.assertNotEqual(rc, 0)
                self.assertIn("no " + field, err)
                for bad in ("yes", "", "01", "0x0"):
                    rc, _, err = self.check(self.GOOD.replace(line, f"{field}={bad}"))
                    self.assertNotEqual(rc, 0)
                    self.assertIn(field + " is not 0 or 1", err)
                rc, _, err = self.check(self.GOOD + field + "=1\n")
                self.assertNotEqual(rc, 0)
                self.assertIn(field + " given twice", err)
                one = self.GOOD.replace(line, field + "=1")
                rc, out, err = self.check(one)
                self.assertEqual(rc, 0, err)
                self.assertEqual(out, one)

    def test_refuses_a_duplicate_address(self):
        rc, _, err = self.check("BL2_AT=0x0C038000\nS_AT=0x0C038000\nNS_AT=0x08088000\nBL2_SETS_OB=0\nBL2_PROTECTED=0\n")
        self.assertNotEqual(rc, 0)
        self.assertIn("the same address", err)
        rc, _, err = self.check("BL2_AT=0x0C010000\nS_AT=0x0C038000\nNS_AT=0x08038000\nBL2_SETS_OB=0\nBL2_PROTECTED=0\n")
        self.assertNotEqual(rc, 0)
        self.assertIn("the same flash offset", err)
        rc, _, err = self.check("BL2_AT=0x0C010000\nS_AT=0x0C038000\nNS_AT=0x08010000\nBL2_SETS_OB=0\nBL2_PROTECTED=0\n")
        self.assertNotEqual(rc, 0)
        self.assertIn("BL2_AT and NS_AT are the same flash offset", err)
        rc, _, err = self.check(self.GOOD + "NS_AT=0x08088000\n")
        self.assertNotEqual(rc, 0)
        self.assertIn("NS_AT given twice", err)

    def test_refuses_an_address_outside_the_flash(self):
        rc, _, err = self.check("BL2_AT=0x0C010000\nS_AT=0x0C038000\nNS_AT=0x08200000\nBL2_SETS_OB=0\nBL2_PROTECTED=0\n")
        self.assertNotEqual(rc, 0)
        self.assertIn("NS_AT 0x08200000 is outside the flash", err)
        rc, _, err = self.check("BL2_AT=0x08000000\nS_AT=0x0C038000\nNS_AT=0x08088000\nBL2_SETS_OB=0\nBL2_PROTECTED=0\n")
        self.assertNotEqual(rc, 0)
        self.assertIn("BL2_AT 0x08000000 is outside the flash", err)


class HwTestTfmWiring(unittest.TestCase):
    def run_n(self, *args):
        r = subprocess.run(["make", "-s", "--no-print-directory", "-n", "hw-test", "GO=true", "PORT=tcp-listen:127.0.0.1:7020",
                            *args], cwd=REPO, capture_output=True, text=True, timeout=120)
        return r.stdout + r.stderr

    def test_hw_tfm_runs_the_wire_test(self):
        out = self.run_n(f"BOARD={BOARD}", "HW_TFM=1", f"DEVICEID={DEVICEID}")
        self.assertIn("TFW_HW_BOARD=stm32h573i-dk", out)
        self.assertIn("-run '^TestTFMWire$'", out)
        self.assertIn("./e2e/", out)

    def test_hw_tfm_hands_the_wire_test_its_board_list(self):
        # TestTFMWire skips a board the list does not name, so a list that
        # did not reach it would pass a run that enrolled nothing.
        out = self.run_n(f"BOARD={BOARD}", "HW_TFM=1", f"DEVICEID={DEVICEID}")
        self.assertIn("TFW_HW_TFM_BOARDS='stm32h573i-dk mps2-an505'", out)

    def test_wire_test_off_by_default(self):
        out = self.run_n(f"BOARD={BOARD}")
        self.assertIn('[ "0" = 1 ]', out)

    def test_hw_tfm_forwards_the_application_reference(self):
        ref = "5a" * 32
        rc, seen, err = run_with_fake_go("hw-test", "PORT=tcp-listen:127.0.0.1:7020", f"BOARD={BOARD}", "HW_TFM=1",
                                         f"DEVICEID={DEVICEID}", f"APP_REFERENCE={ref}")
        self.assertEqual(rc, 0, err)
        # Both go test runs, the SDK's and the TF-M wire test, see it in the
        # environment, as the value and nothing else.
        self.assertEqual(seen, [ref, ref])

    def test_hw_tfm_forwards_the_deviceid(self):
        rc, seen, err = run_with_fake_go("hw-test", "PORT=tcp-listen:127.0.0.1:7020", f"BOARD={BOARD}", "HW_TFM=1",
                                         f"DEVICEID={DEVICEID}", f"APP_REFERENCE={'5a' * 32}",
                                         record="TFW_HW_DEVICEID")
        self.assertEqual(rc, 0, err)
        # The SDK's run checks the frame under it and the enrolment pins it: a
        # TF-M board's DeviceID key is on no wire answer to read it from.
        self.assertEqual(seen, [DEVICEID, DEVICEID])

    def test_hw_tfm_refuses_without_a_deviceid(self):
        rc, seen, err = run_with_fake_go("hw-test", "PORT=tcp-listen:127.0.0.1:7020", f"BOARD={BOARD}", "HW_TFM=1",
                                         "DEVICEID=", f"APP_REFERENCE={'5a' * 32}")
        self.assertNotEqual(rc, 0)
        self.assertIn("DEVICEID=<hex X||Y>", err)
        self.assertEqual(seen, [], "the board run started without the board's DeviceID key")

    def test_a_board_without_tfm_needs_no_deviceid(self):
        rc, seen, err = run_with_fake_go("hw-test", "PORT=tcp-listen:127.0.0.1:7020", f"BOARD={BOARD}", "DEVICEID=",
                                         record="TFW_HW_DEVICEID")
        self.assertEqual(rc, 0, err)
        self.assertEqual(seen, [""])

    def test_hw_tfm_refuses_a_malformed_application_reference(self):
        for ref, why in (("5a" * 31, "62 hex digits, not 64"), ("5a" * 33, "66 hex digits, not 64"),
                         ("zz" * 32, "is not hex")):
            with self.subTest(ref=ref):
                rc, seen, err = run_with_fake_go("hw-test", "PORT=tcp-listen:127.0.0.1:7020", f"BOARD={BOARD}",
                                                 "HW_TFM=1", f"DEVICEID={DEVICEID}", f"APP_REFERENCE={ref}")
                self.assertNotEqual(rc, 0)
                self.assertIn(why, err)
                self.assertEqual(seen, [], "the board run started on a malformed reference")


def run_with_fake_go(target, *args, record="TFW_HW_APP_REFERENCE", env=None):
    """Run make target with GO as a script recording the variable `record` per call: (rc, values seen, stderr).
    env is added to make's environment."""
    with tempfile.TemporaryDirectory() as tmp:
        seen = Path(tmp, "seen")
        seen.touch()
        fake = Path(tmp, "go")
        fake.write_text(f"#!/bin/sh\nprintf '%s\\n' \"${record}\" >> '{seen}'\n")
        fake.chmod(0o755)
        r = subprocess.run(["make", "-s", "--no-print-directory", target, f"GO={fake}",
                            f"HW_ENROLL_RECORDS={tmp}/records", *args],
                           cwd=REPO, env={**os.environ, **(env or {})}, capture_output=True, text=True, timeout=120)
        return r.returncode, seen.read_text().splitlines(), r.stderr


class AppReferenceIsData(unittest.TestCase):
    """APP_REFERENCE comes from a provisioning record: it reaches no shell as syntax (#1605)."""

    PAYLOADS = ("$(touch {mark})", "`touch {mark}`", "'; touch {mark}; '", '"; touch {mark}; "',
                "$(shell touch {mark})", "5a' ] || touch {mark} || [ '")

    def check(self, target, *args):
        for payload in self.PAYLOADS:
            with self.subTest(target=target, payload=payload), tempfile.TemporaryDirectory() as tmp:
                mark = Path(tmp, "ran")
                rc, seen, err = run_with_fake_go(target, *args, "APP_REFERENCE=" + payload.format(mark=mark))
                self.assertFalse(mark.exists(), f"{target} executed text from APP_REFERENCE")
                self.assertNotEqual(rc, 0)
                self.assertIn("REFUSED. APP_REFERENCE", err)
                self.assertEqual(seen, [], "the board run started on a malformed reference")

    def test_hw_test(self):
        self.check("hw-test", "PORT=tcp-listen:127.0.0.1:7020", f"BOARD={BOARD}", "HW_TFM=1",
                   f"DEVICEID={DEVICEID}")

    def test_hw_enroll(self):
        self.check("hw-enroll", "DEVICE=127.0.0.1:7020")

    def test_hw_enroll_forwards_a_valid_reference(self):
        ref = "A5" * 32
        rc, seen, err = run_with_fake_go("hw-enroll", "DEVICE=127.0.0.1:7020", f"APP_REFERENCE={ref}")
        self.assertEqual(rc, 0, err)
        self.assertEqual(seen, [ref])

    def test_hw_enroll_runs_without_a_reference(self):
        # An external control plane (ACME_DIRECTORY) needs no local reference.
        rc, seen, err = run_with_fake_go("hw-enroll", "DEVICE=127.0.0.1:7020", "ACME_DIRECTORY=https://example.com/acme")
        self.assertEqual(rc, 0, err)
        self.assertEqual(seen, [""])

    def test_hw_tfm_refuses_without_an_application_reference(self):
        r = subprocess.run(["make", "-s", "--no-print-directory", "hw-test", "GO=true", "PORT=tcp-listen:127.0.0.1:7020",
                            f"BOARD={BOARD}", "HW_TFM=1", f"DEVICEID={DEVICEID}", "APP_REFERENCE="],
                           cwd=REPO, capture_output=True, text=True, timeout=120)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("APP_REFERENCE=<hex 32 bytes>", r.stderr)


class DeviceIdIsData(unittest.TestCase):
    """DEVICEID comes from a provisioning record too: literal data, and X||Y or nothing (#608)."""

    HW_TEST = ("hw-test", "PORT=tcp-listen:127.0.0.1:7020", f"BOARD={BOARD}")
    HW_ENROLL = ("hw-enroll", "DEVICE=127.0.0.1:7020")

    def refused(self, why, target, *args):
        rc, seen, err = run_with_fake_go(target, *args, record="TFW_HW_DEVICEID")
        self.assertNotEqual(rc, 0)
        self.assertIn(f"{target}: REFUSED. DEVICEID", err)
        self.assertIn(why, err)
        self.assertEqual(seen, [], "the board run started on a malformed DeviceID key")

    def test_no_shell_or_make_runs_its_text(self):
        for run in (self.HW_TEST, (*self.HW_TEST, "HW_TFM=1", f"APP_REFERENCE={'5a' * 32}"), self.HW_ENROLL):
            for payload in AppReferenceIsData.PAYLOADS:
                with self.subTest(run=run, payload=payload), tempfile.TemporaryDirectory() as tmp:
                    mark = Path(tmp, "ran")
                    self.refused("is not hex", *run, "DEVICEID=" + payload.format(mark=mark))
                    self.assertFalse(mark.exists(), f"{run[0]} executed text from DEVICEID")

    def test_refuses_what_the_go_readers_refuse(self):
        # The last is the SEC 1 form: the Go readers take X||Y and add the 04 themselves.
        for value, why in (("c3" * 63, "126 hex digits, not 128"), ("c3" * 65, "130 hex digits, not 128"),
                           ("c3" * 63 + "c", "127 hex digits, not 128"), ("zz" * 64, "is not hex"),
                           ("04" + DEVICEID, "without the 04 prefix")):
            for run in (self.HW_TEST, self.HW_ENROLL):
                with self.subTest(run=run[0], value=value):
                    self.refused(why, *run, f"DEVICEID={value}")

    def test_forwards_a_valid_key(self):
        for value in (DEVICEID, DEVICEID.upper()):
            for run in (self.HW_TEST, self.HW_ENROLL):
                with self.subTest(run=run[0], value=value):
                    rc, seen, err = run_with_fake_go(*run, f"DEVICEID={value}", record="TFW_HW_DEVICEID")
                    self.assertEqual(rc, 0, err)
                    self.assertEqual(seen, [value])

    def test_runs_without_a_key(self):
        # A board that sends its key needs none: unset, and empty as make boot-enrol passes it.
        for run in (self.HW_TEST, self.HW_ENROLL):
            for given in ((), ("DEVICEID=",)):
                with self.subTest(run=run[0], given=given):
                    rc, seen, err = run_with_fake_go(*run, *given, record="TFW_HW_DEVICEID")
                    self.assertEqual(rc, 0, err)
                    self.assertEqual(seen, [""])


class HwInputsWinOverTheirExports(unittest.TestCase):
    """What DEVICEID, APP_REFERENCE and CRI_DIGEST say reaches the run, whatever else sets the names they are exported as (#608)."""

    HW_TEST = ("hw-test", "PORT=tcp-listen:127.0.0.1:7020", f"BOARD={BOARD}")
    HW_ENROLL = ("hw-enroll", "DEVICE=127.0.0.1:7020")
    # Each input: a valid value, another, and the targets that hand it on.
    INPUTS = {"DEVICEID": (DEVICEID, "4d" * 64, (HW_TEST, HW_ENROLL)),
              "APP_REFERENCE": ("5a" * 32, "4d" * 32, (HW_TEST, HW_ENROLL)),
              "CRI_DIGEST": ("7e" * 32, "4d" * 32, (HW_TEST,))}

    def test_a_conflicting_export_loses(self):
        for name, (value, other, runs) in self.INPUTS.items():
            exported = f"TFW_HW_{name}"
            # On this make's command line, from a parent make's, and from an environment make -e puts first.
            for args, env in (((f"{exported}={other}",), None),
                              ((), {"MAKEFLAGS": f" -- {exported}={other}"}),
                              (("-e",), {exported: other})):
                for run in runs:
                    for given in (value, ""):
                        with self.subTest(run=run[0], name=name, args=args, env=env, given=given):
                            rc, seen, err = run_with_fake_go(*run, f"{name}={given}", *args, record=exported, env=env)
                            self.assertEqual(rc, 0, err)
                            self.assertEqual(seen, [given])

    def test_a_conflicting_exports_text_never_runs(self):
        # make expands a recursive command-line variable to export it to the first $(shell), before any recipe's own value of it.
        for name, (value, _, runs) in self.INPUTS.items():
            exported = f"TFW_HW_{name}"
            for run in runs:
                for by_parent in (False, True):
                    with self.subTest(run=run[0], name=name, by_parent=by_parent), tempfile.TemporaryDirectory() as tmp:
                        mark = Path(tmp, "ran")
                        text = f"$(shell touch {mark})"
                        # A parent make hands its command line down with each $ doubled and each space escaped.
                        args, env = ((), {"MAKEFLAGS": " -- " + f"{exported}={text}".replace("$", "$$").replace(" ", "\\ ")}) \
                            if by_parent else ((f"{exported}={text}",), None)
                        rc, seen, err = run_with_fake_go(*run, f"{name}={value}", *args, record=exported, env=env)
                        self.assertFalse(mark.exists(), f"make executed text from {exported}")
                        self.assertEqual(rc, 0, err)
                        self.assertEqual(seen, [value])


class CriDigestIsData(unittest.TestCase):
    """CRI_DIGEST is literal data as DEVICEID and APP_REFERENCE are: 64 hex digits or nothing (#608)."""

    HW_TEST = ("hw-test", "PORT=tcp-listen:127.0.0.1:7020", f"BOARD={BOARD}")
    TFM = ("HW_TFM=1", f"DEVICEID={DEVICEID}", f"APP_REFERENCE={'5a' * 32}")

    def refused(self, why, *args, env=None):
        rc, seen, err = run_with_fake_go(*args, record="TFW_HW_CRI_DIGEST", env=env)
        self.assertNotEqual(rc, 0)
        self.assertIn("hw-test: REFUSED. CRI_DIGEST", err)
        self.assertIn(why, err)
        self.assertEqual(seen, [], "the board run started on a malformed digest")

    def test_no_shell_or_make_runs_its_text(self):
        for run in (self.HW_TEST, (*self.HW_TEST, *self.TFM)):
            for payload in AppReferenceIsData.PAYLOADS:
                for by_env in (False, True):
                    with self.subTest(run=run, payload=payload, by_env=by_env), tempfile.TemporaryDirectory() as tmp:
                        mark = Path(tmp, "ran")
                        text = payload.format(mark=mark)
                        if by_env:
                            self.refused("is not hex", *run, env={"CRI_DIGEST": text})
                        else:
                            self.refused("is not hex", *run, f"CRI_DIGEST={text}")
                        self.assertFalse(mark.exists(), "hw-test executed text from CRI_DIGEST")

    def test_refuses_what_is_not_64_hex_digits(self):
        for value, why in (("7e" * 31, "62 hex digits, not 64"), ("7e" * 33, "66 hex digits, not 64"),
                           ("7e" * 31 + "7", "63 hex digits, not 64"), ("zz" * 32, "is not hex")):
            with self.subTest(value=value):
                self.refused(why, *self.HW_TEST, f"CRI_DIGEST={value}")

    def test_forwards_a_valid_digest(self):
        for value in ("7e" * 32, "7E" * 32):
            for tfm in ((), self.TFM):
                with self.subTest(value=value, tfm=tfm):
                    rc, seen, err = run_with_fake_go(*self.HW_TEST, *tfm, f"CRI_DIGEST={value}", record="TFW_HW_CRI_DIGEST")
                    self.assertEqual(rc, 0, err)
                    self.assertEqual(seen[0], value)


class HwTfmRows(unittest.TestCase):
    """HW_TFM=1 with no HW_TEST_RUN selects the rows a TF-M image answers, not the board's soft-tier list (#608)."""

    TFM = ("HW_TFM=1", f"DEVICEID={DEVICEID}", f"APP_REFERENCE={'5a' * 32}")
    CRI = "CRI_DIGEST=" + "7e" * 32
    # The two rows that check the signature against the digest CRI_DIGEST names.
    DIGEST_ROWS = {"AttestCSRSignatureVerifiesOverTheKnownDigest", "AttestCSRSignatureIsOverTheNonce"}

    def sdk_run(self, *args, board=BOARD):
        """The SDK suite's go test command line and its TFW_HW_ROWS, of one make hw-test."""
        run = ("hw-test", "PORT=tcp-listen:127.0.0.1:7020", f"BOARD={board}", *args)
        rc, argv, err = run_with_fake_go(*run, record="*")
        self.assertEqual(rc, 0, err)
        rc, rows, err = run_with_fake_go(*run, record="TFW_HW_ROWS")
        self.assertEqual(rc, 0, err)
        self.assertTrue(argv[0].endswith("./cmd/tfwctl"), argv[0])
        return argv[0], rows[0]

    def selected(self, *args, board=BOARD):
        """The TestFirmware rows a HW_TFM=1 run selects by name."""
        argv, rows = self.sdk_run(*self.TFM, *args, board=board)
        self.assertEqual(rows, "", "the board's own row list is asked for too")
        m = re.search(r" -run \^TestFirmware\(([A-Za-z0-9|]+)\)\$ ", argv)
        self.assertIsNotNone(m, f"no row list in {argv}")
        return m.group(1).split("|")

    def test_the_rows_are_the_qemu_wire_tests(self):
        # QEMU runs its list against the same image in CI, so that list is what the image answers.
        text = (REPO / "test/integration/cortex-m/qemu_tfm_wire_test.sh").read_text()
        want = "|".join(re.findall(r"^(?:caps|attest|cert|csr)='([A-Za-z0-9|]+)'$", text, re.M)).split("|")
        self.assertGreater(len(want), len(self.DIGEST_ROWS))
        for board in (BOARD, "mps2-an505"):
            with self.subTest(board=board):
                self.assertEqual(sorted(self.selected(self.CRI, board=board)), sorted(want))

    def test_the_digest_rows_need_a_digest(self):
        with_digest = set(self.selected(self.CRI))
        self.assertEqual(with_digest - set(self.selected()), self.DIGEST_ROWS)
        self.assertEqual(with_digest - set(self.selected("CRI_DIGEST=")), self.DIGEST_ROWS)

    def test_every_row_is_a_test(self):
        text = "".join(p.read_text() for p in (REPO / "sdk/go/cmd/tfwctl").glob("e2e_*_test.go"))
        for row in self.selected(self.CRI):
            with self.subTest(row=row):
                self.assertIn(f"func TestFirmware{row}(t *testing.T)", text)

    def test_a_named_run_wins(self):
        argv, rows = self.sdk_run(*self.TFM, "HW_TEST_RUN=^TestFirmwareCaps$$")
        self.assertIn(" -run ^TestFirmwareCaps$ ", argv)
        self.assertEqual(rows, "")

    def test_a_run_without_tfm_keeps_the_boards_rows(self):
        for off in ((), ("HW_TFM=0",)):
            with self.subTest(off=off):
                argv, rows = self.sdk_run(*off, self.CRI)
                self.assertNotIn(" -run ", argv)
                self.assertEqual(rows, "1")

    def test_a_board_without_tfm_is_refused_before_the_run(self):
        rc, seen, err = run_with_fake_go("hw-test", "PORT=tcp-listen:127.0.0.1:7020", "BOARD=atmega2560", *self.TFM)
        self.assertNotEqual(rc, 0)
        self.assertIn("HW_TFM=1 is for a board with TF-M under it", err)
        self.assertEqual(seen, [], "the board run started on a board with no TF-M image")

    def test_a_dialled_tcp_port_is_refused_before_the_run(self):
        # TestTFMWire opens a serial port or listens for the board; it does not dial, so tcp: would enrol nothing.
        dial = "PORT=tcp:board.example.com:7020"
        rc, seen, err = run_with_fake_go("hw-test", dial, f"BOARD={BOARD}", *self.TFM)
        self.assertNotEqual(rc, 0)
        self.assertIn("hw-test: REFUSED. HW_TFM=1", err)
        self.assertEqual(seen, [], "the SDK rows started on a port the enrolment does not open")
        rc, seen, err = run_with_fake_go("hw-test", dial, f"BOARD={BOARD}")
        self.assertEqual(rc, 0, err)
        self.assertEqual(len(seen), 1)


class TfmBenchProcedure(unittest.TestCase):
    """The bench procedure on the board's page, steps 3 to 5, and the targets' own text name the same commands."""

    PAGE = REPO / "docs" / "boards" / f"{BOARD}.md"

    def setUp(self):
        self.work = Path(tempfile.mkdtemp(prefix="tfm-bench-test-"))
        self.addCleanup(shutil.rmtree, self.work)

    def commands(self, targets="tfm-[a-z-]+"):
        section = self.PAGE.read_text().split("\n## TF-M bench run")[1].split("\n## ")[0]
        found = re.findall(rf"`(make ({targets}) BOARD={BOARD}[^`]*)`", " ".join(section.split()))
        return {target: command for command, target in found}

    def test_the_record_and_the_write_name_one_tool(self):
        # make tfm-flash reads TZEN from the file its own CM_FLASH_TOOL's record has: another tool's is not found.
        tools = {target: re.findall(r"CM_FLASH_TOOL=(\S+)", command)
                 for target, command in self.commands("board-record|tfm-flash").items()}
        self.assertEqual(tools, {"board-record": ["pyocd"], "tfm-flash": ["pyocd"]})

    def make(self, *args):
        r = subprocess.run(["make", "-s", "--no-print-directory", f"BOARD={BOARD}", *args], cwd=REPO,
                           capture_output=True, text=True, timeout=120)
        return r.returncode, r.stdout + r.stderr

    def test_every_step_works_in_the_same_directory(self):
        commands = self.commands()
        self.assertEqual(set(commands), {"tfm-secure-dev", "tfm-ns-image", "tfm-image-set", "tfm-flash"})
        for target, command in commands.items():
            with self.subTest(target=target):
                self.assertIn("TFM_WORK=<dir>", command.split())

    def test_the_image_set_refusal_names_the_procedures_build(self):
        ns = self.work / "ns.bin"
        ns.write_bytes(b"NS")
        rc, out = self.make("tfm-image-set", f"TFM_WORK={self.work}", f"TFM_NS_IMAGE={ns}")
        self.assertNotEqual(rc, 0)
        self.assertIn("REFUSED", out)
        self.assertIn(self.commands()["tfm-secure-dev"].replace("<dir>", str(self.work)), out)

    def test_the_bench_tables_wire_run_names_its_inputs(self):
        # HW_TFM=1 refuses to start without DEVICEID and APP_REFERENCE; the first three pick the board.
        # One command, wherever it is given: the ADR's bench row and remaining slice, and the page's step 6.
        adr = (REPO / "docs" / "multi-arch" / "adr-stm32h573i-dk-onboarding.md").read_text()
        rows = [line for line in adr.splitlines() if line.startswith("| 14 | bench |")]
        self.assertEqual(len(rows), 1, rows)
        remaining = adr.split("\n### Remaining slices")[1].split("\n## ")[0]
        page = (REPO / "docs" / "boards" / f"{BOARD}.md").read_text()
        step = page.split("\n## TF-M bench run")[1].split("\n6. ")[1].split("\n## ")[0]
        for name, text in {"bench row": rows[0], "remaining slice": remaining, "page step 6": step}.items():
            with self.subTest(where=name):
                runs = [run for run in re.findall(r"`make hw-test ([^`]*)`", text) if "HW_TFM=1" in run]
                self.assertEqual([re.findall(r"([A-Z_]+)=", run) for run in runs],
                                 [["BOARD", "PORT", "CM_PROBE_SERIAL", "HW_TFM", "DEVICEID", "APP_REFERENCE",
                                   "CRI_DIGEST"]])
                self.assertIn(f"BOARD={BOARD}", runs[0].split())

    def test_the_layout_help_names_the_procedures_build(self):
        # As make help prints it.
        rc, out = self.make("help")
        self.assertEqual(rc, 0, out)
        lines = [line for line in out.splitlines() if re.search(r"\x1b\[36mtfm-layout +\x1b\[0m ", line)]
        self.assertEqual(len(lines), 1, lines)
        self.assertIn("make tfm-secure-dev", lines[0])


if __name__ == "__main__":
    unittest.main()
