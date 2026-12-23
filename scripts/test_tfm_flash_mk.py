# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# make tfm-image-set and make tfm-flash (row #608 slice 9) against a stub STM32_Programmer_CLI that logs
# every call and keeps what it is given in a directory: the three refusals (no record, TZEN off in the
# record, a set that is not one build), the addresses from TF-M's flash_layout.h, and no option-byte,
# RDP, erase or OTP command on any path. No board, no probe.
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
BOARD = "stm32h573i-dk"
PROBE = "TESTPROBE"
FLASH_TOTAL = 2097152

STUB = """#!/bin/sh
echo "$*" >> "$STUB_LOG"
while [ $# -gt 0 ]; do
  case "$1" in
    -d) cp "$2" "$STUB_MEM/$3"; shift 3;;
    -u) cp "$STUB_MEM/$2" "$4"; shift 4;;
    *) shift;;
  esac
done
"""

LAYOUT = """#define BL2_SIZE (0x10000)
#define FLASH_AREA_BL2_OFFSET (0x0)
#define FLASH_AREA_0_OFFSET (FLASH_AREA_BL2_OFFSET + BL2_SIZE)
#ifdef BL2
#define FLASH_AREA_1_OFFSET (0x100000U)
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
        (self.work / "build" / "CMakeCache.txt").write_text("MCUBOOT_IMAGE_NUMBER:STRING=2\n")
        inc = self.work / "tf-m" / "platform" / "ext" / "target" / "stm" / "stm32h573i_dk" / "include"
        inc.mkdir(parents=True)
        (inc / "flash_layout.h").write_text(LAYOUT)
        (self.work / "build" / "bin" / "bl2.bin").write_bytes(b"BL2" * 100)
        (self.work / "build" / "bin" / "tfm_s_signed.bin").write_bytes(b"SEC" * 100)
        self.ns = self.tmp / "ns_signed.bin"
        self.ns.write_bytes(b"NSF" * 100)

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def make(self, target, *args, dry=False):
        env = dict(os.environ, PATH=f"{self.bin}:{os.environ['PATH']}", STUB_LOG=str(self.log), STUB_MEM=str(self.mem))
        cmd = ["make", "-s", "--no-print-directory"] + (["-n"] if dry else []) + [
            f"BOARD={BOARD}", f"TFM_WORK={self.work}", f"CM_RECORD_DIR={self.rec}", target, *args]
        r = subprocess.run(cmd, cwd=REPO, env=env, capture_output=True, text=True, timeout=120)
        return r.returncode, r.stdout + r.stderr

    def record(self, tzen):
        f = self.rec / f"{BOARD}-{PROBE}-20260101T000000Z.flash.bin"
        f.write_bytes(b"\xff" * FLASH_TOTAL)
        subprocess.run(f"sha256sum {f} > {f}.sha256", shell=True, check=True)
        (self.rec / f"{BOARD}-{PROBE}-20260101T000000Z.optionbytes.txt").write_text(
            f"   USER_SECURE Option Bytes:\n     TZEN         : {tzen} (Trust zone)\n")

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

    def test_layout_addresses(self):
        self.image_set()
        env = (self.work / "flash" / "layout.env").read_text()
        self.assertEqual(env.split(), ["BL2_AT=0x0C000000", "S_AT=0x0C010000", "NS_AT=0x08100000"])

    def test_layout_target_runs_the_checked_layout(self):
        rc, out = self.make("tfm-layout", dry=True)
        self.assertEqual(rc, 0, out)
        self.assertIn(f'scripts/tfm-flash-layout.sh "stm/stm32h573i_dk" "{self.work}" 0x0C000000 0x08000000', out)
        self.assertIn(f"scripts/tfm-layout-check.sh 0x0C000000 0x08000000 {FLASH_TOTAL}", out)
        rc, out = self.make("tfm-layout")
        self.assertEqual(rc, 0, out)
        self.assertEqual(out.split(), ["BL2_AT=0x0C000000", "S_AT=0x0C010000", "NS_AT=0x08100000"])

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
        self.assertIn("owner's (CA 583)", out)
        self.assertEqual(self.calls(), [])

    def test_refuses_mixed_set(self):
        self.image_set()
        self.record("0xB4")
        (self.work / "flash" / "ns.bin").write_bytes(b"OTHER" * 10)
        rc, out = self.flash()
        self.assertNotEqual(rc, 0)
        self.assertIn("is not one build", out)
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
        flash = self.work / "flash"
        self.assertEqual(writes, [[str(flash / "bl2.bin"), "0x0C000000"],
                                  [str(flash / "s.bin"), "0x0C010000"],
                                  [str(flash / "ns.bin"), "0x08100000"]])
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

    def test_probe_args_naming_option_bytes_refused(self):
        self.image_set()
        self.record("0xB4")
        rc, out = self.make("tfm-flash", f"CM_PROBE_SERIAL={PROBE}", "CM_PROBE_ARGS=-ob")
        self.assertNotEqual(rc, 0)
        self.assertIn("REFUSED", out)
        self.assertEqual(self.calls(), [])



class TfmLayoutCheck(unittest.TestCase):
    GOOD = "BL2_AT=0x0C000000\nS_AT=0x0C010000\nNS_AT=0x08100000\n"

    def check(self, text):
        r = subprocess.run(["scripts/tfm-layout-check.sh", "0x0C000000", "0x08000000", str(FLASH_TOTAL)], cwd=REPO,
                           input=text, capture_output=True, text=True, timeout=60)
        return r.returncode, r.stdout, r.stderr

    def test_passes_a_good_layout_through(self):
        rc, out, err = self.check(self.GOOD)
        self.assertEqual(rc, 0, err)
        self.assertEqual(out, self.GOOD)

    def test_refuses_a_missing_address(self):
        rc, _, err = self.check("BL2_AT=0x0C000000\nNS_AT=0x08100000\n")
        self.assertNotEqual(rc, 0)
        self.assertIn("no S_AT", err)

    def test_refuses_a_duplicate_address(self):
        rc, _, err = self.check("BL2_AT=0x0C010000\nS_AT=0x0C010000\nNS_AT=0x08100000\n")
        self.assertNotEqual(rc, 0)
        self.assertIn("the same address", err)
        rc, _, err = self.check("BL2_AT=0x0C000000\nS_AT=0x0C010000\nNS_AT=0x08010000\n")
        self.assertNotEqual(rc, 0)
        self.assertIn("the same flash offset", err)
        rc, _, err = self.check(self.GOOD + "NS_AT=0x08100000\n")
        self.assertNotEqual(rc, 0)
        self.assertIn("NS_AT given twice", err)

    def test_refuses_an_address_outside_the_flash(self):
        rc, _, err = self.check("BL2_AT=0x0C000000\nS_AT=0x0C010000\nNS_AT=0x08200000\n")
        self.assertNotEqual(rc, 0)
        self.assertIn("NS_AT 0x08200000 is outside the flash", err)
        rc, _, err = self.check("BL2_AT=0x08000000\nS_AT=0x0C010000\nNS_AT=0x08100000\n")
        self.assertNotEqual(rc, 0)
        self.assertIn("BL2_AT 0x08000000 is outside the flash", err)


class HwTestTfmWiring(unittest.TestCase):
    def run_n(self, *args):
        r = subprocess.run(["make", "-s", "--no-print-directory", "-n", "hw-test", "GO=true", "PORT=tcp-listen:127.0.0.1:7020",
                            *args], cwd=REPO, capture_output=True, text=True, timeout=120)
        return r.stdout + r.stderr

    def test_hw_tfm_runs_the_wire_test(self):
        out = self.run_n(f"BOARD={BOARD}", "HW_TFM=1")
        self.assertIn("TFW_HW_BOARD=stm32h573i-dk", out)
        self.assertIn("-run '^TestTFMWire$'", out)
        self.assertIn("./e2e/", out)

    def test_wire_test_off_by_default(self):
        out = self.run_n(f"BOARD={BOARD}")
        self.assertIn('[ "0" = 1 ]', out)

    def test_hw_tfm_forwards_the_application_reference(self):
        ref = "5a" * 32
        rc, seen, err = run_with_fake_go("hw-test", "PORT=tcp-listen:127.0.0.1:7020", f"BOARD={BOARD}", "HW_TFM=1",
                                         f"APP_REFERENCE={ref}")
        self.assertEqual(rc, 0, err)
        # Both go test runs, the SDK's and the TF-M wire test, see it in the
        # environment, as the value and nothing else.
        self.assertEqual(seen, [ref, ref])

    def test_hw_tfm_refuses_a_malformed_application_reference(self):
        for ref, why in (("5a" * 31, "62 hex digits, not 64"), ("5a" * 33, "66 hex digits, not 64"),
                         ("zz" * 32, "is not hex")):
            with self.subTest(ref=ref):
                rc, seen, err = run_with_fake_go("hw-test", "PORT=tcp-listen:127.0.0.1:7020", f"BOARD={BOARD}",
                                                 "HW_TFM=1", f"APP_REFERENCE={ref}")
                self.assertNotEqual(rc, 0)
                self.assertIn(why, err)
                self.assertEqual(seen, [], "the board run started on a malformed reference")


def run_with_fake_go(target, *args):
    """Run make target with GO as a script recording TFW_HW_APP_REFERENCE per call: (rc, values seen, stderr)."""
    with tempfile.TemporaryDirectory() as tmp:
        seen = Path(tmp, "seen")
        seen.touch()
        fake = Path(tmp, "go")
        fake.write_text(f"#!/bin/sh\nprintf '%s\\n' \"$TFW_HW_APP_REFERENCE\" >> '{seen}'\n")
        fake.chmod(0o755)
        r = subprocess.run(["make", "-s", "--no-print-directory", target, f"GO={fake}",
                            f"HW_ENROLL_RECORDS={tmp}/records", *args],
                           cwd=REPO, capture_output=True, text=True, timeout=120)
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
        self.check("hw-test", "PORT=tcp-listen:127.0.0.1:7020", f"BOARD={BOARD}", "HW_TFM=1")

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
                            f"BOARD={BOARD}", "HW_TFM=1", "APP_REFERENCE="],
                           cwd=REPO, capture_output=True, text=True, timeout=120)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("APP_REFERENCE=<hex 32 bytes>", r.stderr)


if __name__ == "__main__":
    unittest.main()
