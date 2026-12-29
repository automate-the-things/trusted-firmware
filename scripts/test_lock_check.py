"""Tests for `make lock-check`: the protection of the soft root's UDS.

SPEC row device-provisioning, R6 (docs/device-provisioning/engineering.md):
the operator writes the lock bits, and the provisioning flow reads them back
and refuses to call the part provisioned unless they lock the UDS. The recipe
is ARCH_LOCK_CHECK in mk/arch/avr.mk; the bits are the board's
BOOT_LOCK_PROGRAMMED.

The lock bytes here are literals on purpose, against each board's profile:
a value computed from that profile would move with it. No board and no
avr-gcc: the real make target runs against slice 3's stand-in `avrdude`.

A board with no lock check is refused with its architecture's reason, and so
is a board whose architecture gives none. Those cases run with every probe
tool replaced by scripts/fake_probe_tool.py, which records any call.

The STM32H573 is checked over a debug probe (mk/arch/cortex-m.mk), against the
same stand-in: its register values are literals of RM0481 Rev 6. No real part
has been read with these commands.
"""

import json
import os
import pathlib
import re
import shutil
import stat
import subprocess
import tempfile
import unittest
from unittest import mock

import test_cortex_m_flash
from test_boot_flash_eesave import FAKE_AVRDUDE, ROOT

BOARD = "atmega2560"

# What the refusal of a Cortex-M board says, of lock-check and of
# boot-provision-uds alike. A development row names where the board's secret
# goes instead, and the issue that moves it.
EMULATED = {board: ("is an emulated board: it has nothing to lock",)
            for board in ("mps2-an500", "mps2-an505")}
DEVELOPMENT = {"rp2350-pico2w": ("development row", "OTP", "#1893"),
               "frdm-mcxn947": ("development row", "EdgeLock", "#426")}
NO_CHECK_YET = {"nrf54l15-dk": ("has no lock check yet",)}


def arch_file(directory, *lines):
    """ARCH=<name> for an architecture file of the test's own, which is the
    AVR one with `lines` after it: make reads mk/arch/$(ARCH).mk."""
    path = pathlib.Path(directory) / "own-arch.mk"
    path.write_text("\n".join(["include mk/arch/avr.mk", *lines, ""]))
    name = os.path.relpath(path.with_suffix(""), ROOT / "mk" / "arch")
    return f"ARCH={name}"


class StandIn(unittest.TestCase):
    """`make lock-check` against the stand-in avrdude; no tests of its own."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = pathlib.Path(self.tmp.name)
        bindir = self.dir / "bin"
        bindir.mkdir()
        fake = bindir / "avrdude"
        fake.write_text(FAKE_AVRDUDE)
        fake.chmod(fake.stat().st_mode | stat.S_IXUSR)
        self.state = self.dir / "part.json"
        self.log = self.dir / "avrdude.log"
        self.env = dict(os.environ,
                        PATH=f"{bindir}{os.pathsep}{os.environ['PATH']}",
                        FAKE_AVRDUDE_STATE=str(self.state),
                        FAKE_AVRDUDE_LOG=str(self.log))

    def tearDown(self):
        self.tmp.cleanup()

    def lock_check(self, lock, board=BOARD, extra=()):
        self.state.write_text(json.dumps(
            {"lfuse": "0xff", "hfuse": "0xff", "efuse": "0xff", "lock": lock}))
        self.log.write_text("")
        return subprocess.run(
            ["make", "--no-print-directory", "lock-check", f"BOARD={board}",
             f"BUILD_DIR={self.dir / 'build'}", *extra],
            cwd=ROOT, env=self.env, capture_output=True, text=True)

    def calls(self):
        return [json.loads(l) for l in self.log.read_text().splitlines()]

    def assert_read_only(self):
        for call in self.calls():
            self.assertFalse(any(":w:" in a for a in call), call)


class LockCheck(StandIn):

    def test_the_operators_value_passes(self):
        # docs/device-provisioning/user.md step 9 ("Lock bits, only now") writes 0x0C.
        r = self.lock_check("0x0c")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("the UDS is locked", r.stdout)
        self.assertIn("0x33", r.stdout)
        self.assert_read_only()

    def test_every_bit_programmed_passes(self):
        r = self.lock_check("0x00")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_an_unlocked_part_is_refused(self):
        r = self.lock_check("0xff")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("REFUSED", r.stderr)
        for named in ("LB1 (bit 0)", "LB2 (bit 1)", "BLB11 (bit 4)", "BLB12 (bit 5)"):
            self.assertIn(named, r.stderr)
        self.assertIn("docs/device-provisioning/user.md, step 9", r.stderr)
        self.assert_read_only()

    def test_the_factory_lock_byte_is_refused(self):
        # The bench Mega's factory 0xCF: BLB1 mode 3, LB unprogrammed.
        r = self.lock_check("0xcf")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("read 1: LB1 (bit 0) LB2 (bit 1).", r.stderr)
        self.assertNotIn("BLB1", r.stderr.split("read 1:")[1])

    def test_one_bit_short_is_refused_and_named(self):
        # 0x0C with BLB11 (bit 4) left unprogrammed.
        r = self.lock_check("0x1c")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("read 1: BLB11 (bit 4).", r.stderr)
        for other in ("LB1 ", "LB2 ", "BLB12"):
            self.assertNotIn(other, r.stderr.split("read 1:")[1])

    def test_an_unreadable_lock_byte_is_refused(self):
        r = self.lock_check("error")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("could not read the lock byte", r.stderr)

    def test_a_board_with_no_expected_value_is_refused(self):
        # The ATtiny85's profile names no BOOT_LOCK_PROGRAMMED: refused at
        # parse time, before avrdude is ever run.
        r = self.lock_check("0x00", board="attiny85")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("names no BOOT_LOCK_PROGRAMMED", r.stderr)
        self.assertEqual(self.calls(), [])


class LockCheckSmallParts(StandIn):
    """The ATmega328P and ATmega32U4: the same lock byte as the Mega.

    Each data sheet's Lock Bit Byte table (328P DS40002061B §28.1 Table 28-1,
    32U4 Atmel-7766J §28.1 Table 28-1) puts BLB12:BLB11 at bits 5:4, BLB02:BLB01
    at 3:2 and LB2:LB1 at 1:0, so the protecting value is 0x0C and the mask
    0x33. Literals, per board, as above.
    """

    def test_the_protecting_value_passes(self):
        for board in ("atmega328p", "atmega32u4"):
            with self.subTest(board=board):
                r = self.lock_check("0x0c", board=board)
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertIn("the UDS is locked", r.stdout)
                self.assertIn("0x33", r.stdout)

    def test_an_unlocked_part_is_refused(self):
        for board in ("atmega328p", "atmega32u4"):
            with self.subTest(board=board):
                r = self.lock_check("0xff", board=board)
                self.assertNotEqual(r.returncode, 0, r.stdout)
                self.assertIn("REFUSED", r.stderr)
                for named in ("LB1 (bit 0)", "LB2 (bit 1)", "BLB11 (bit 4)",
                              "BLB12 (bit 5)"):
                    self.assertIn(named, r.stderr)

    def test_one_bit_short_is_refused_and_named(self):
        # 0x0C with BLB12 (bit 5) left unprogrammed on the 328P, LB1 (bit 0)
        # on the 32U4.
        for board, lock, short, others in (
                ("atmega328p", "0x2c", "BLB12 (bit 5)", ("LB1 ", "LB2 ", "BLB11")),
                ("atmega32u4", "0x0d", "LB1 (bit 0)", ("LB2 ", "BLB11", "BLB12"))):
            with self.subTest(board=board):
                r = self.lock_check(lock, board=board)
                self.assertNotEqual(r.returncode, 0, r.stdout)
                self.assertIn(f"read 1: {short}.", r.stderr)
                for other in others:
                    self.assertNotIn(other, r.stderr.split("read 1:")[1])


class LockCheckNoReason(StandIn):
    """An architecture file that does not say whether the check may run."""

    def test_an_architecture_that_defines_no_refusal_is_refused(self):
        # The same file with the variable in it passes: the refusal is for its absence.
        r = self.lock_check("0x0c", extra=[arch_file(self.dir)])
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        r = self.lock_check("0x0c", extra=[
            arch_file(self.dir, "undefine ARCH_LOCK_CHECK_REFUSED")])
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("lock-check: REFUSED.", r.stderr)
        self.assertIn("does not define ARCH_LOCK_CHECK_REFUSED", r.stderr)
        self.assertEqual(self.calls(), [])

    def test_blank_lock_bits_are_no_lock_bits(self):
        r = self.lock_check("0xff", extra=["BOOT_LOCK_PROGRAMMED=$(EMPTY) $(EMPTY)"])
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("names no BOOT_LOCK_PROGRAMMED", r.stderr)
        self.assertEqual(self.calls(), [])


class LockCheckCortexM(test_cortex_m_flash.Bench):
    """The Cortex-M and ESP32 boards that have no lock check."""

    def assert_each_refused(self, boards, *extra):
        for board, reason in boards.items():
            with self.subTest(board=board, extra=extra):
                r = self.make("lock-check", f"BOARD={board}", *extra)
                self.assertNotEqual(r.returncode, 0, r.stdout)
                self.assertIn(f"lock-check: REFUSED. {board} ", r.stderr)
                for words in reason:
                    self.assertIn(words, r.stderr)
                self.assertNotIn("BOOT_LOCK_PROGRAMMED", r.stderr)
                self.assertEqual(self.calls(), [])

    def test_an_emulated_board_is_refused_with_the_reason(self):
        self.assert_each_refused(EMULATED)

    def test_a_development_row_names_where_its_secret_goes(self):
        self.assert_each_refused(DEVELOPMENT)

    def test_a_board_with_no_cited_protection_keeps_its_refusal(self):
        # The last two have no soft-root row either.
        self.assert_each_refused({**NO_CHECK_YET,
                                  "nucleo-h563zi": ("has no lock check yet",),
                                  "frdm-imx95-m7": ("has no lock check yet",)})

    def test_an_esp32_board_is_refused_with_the_reason(self):
        self.assert_each_refused({board: ("is an ESP-IDF board",)
                                  for board in ("esp32p4-poe", "esp32-qemu")})

    def test_a_refused_board_makes_no_probe_call(self):
        # Nor does a caller open the check: with a probe named, AVR lock bits
        # given, or the reason emptied from the command line or by make -e.
        boards = {**EMULATED, **DEVELOPMENT, **NO_CHECK_YET}
        self.assert_each_refused(boards, "CM_PROBE_SERIAL=SN1", "BOOT_LOCK_PROGRAMMED=0:LB1 1:LB2")
        self.env["ARCH_LOCK_CHECK_REFUSED"] = ""
        for board in boards:
            for extra in ("ARCH_LOCK_CHECK_REFUSED=", "-e"):
                with self.subTest(board=board, extra=extra):
                    r = self.make("lock-check", f"BOARD={board}", "CM_PROBE_SERIAL=SN1", extra)
                    self.assertNotEqual(r.returncode, 0, r.stdout)
                    self.assertIn("lock-check: REFUSED. mk/arch/cortex-m.mk", r.stderr)
                    self.assertEqual(self.calls(), [])

    def test_the_environment_gives_no_reason_and_no_expected_value(self):
        for name, value in (("CM_LOCK_NONE_WHY", "is locked"),
                            ("CM_LOCK_PARTS", "WRP=WRP1R_CUR:0x0:0x0:0x1")):
            with self.subTest(name=name), mock.patch.dict(self.env, {name: value}):
                self.assert_each_refused(NO_CHECK_YET, "CM_PROBE_SERIAL=SN1", "CM_FLASH_TOOL=pyocd")
        self.assert_each_refused(NO_CHECK_YET, "CM_LOCK_NONE_WHY=is locked")


class LockCheckStm32h5(test_cortex_m_flash.Bench):
    """`make lock-check` on the STM32H573I-DK, against the stand-in pyocd.

    The values are RM0481 Rev 6's, never the profile's: WRP1R_CUR bit 0 is 0
    when sectors 0 to 3 are write protected (7.11.35), and HDP1R_CUR holds the
    hide area's first sector in bits 6:0 and its last in 22:16 (7.11.39).
    """

    BOARD = "stm32h573i-dk"
    SR, WRP, HDP, UID = 0xE00E40FC, 0x400220E8, 0x400220F8, 0x08FFF800
    WRP_SET, WRP_OPEN = 0xFFFFFFFE, 0xFFFFFFFF
    HDP_SET, HDP_OPEN = 0x00030000, 0x00000001
    PORT_READ = ["initdp", "writeap 0 0x04 0xE00E40FC", "readap 0 0x0C"]
    WRP_SHORT = "WRP1R_CUR reads 0xffffffff, asked for 0x00000000 in bits 0x00000001"
    HDP_SHORT = "HDP1R_CUR reads 0x00000001, asked for 0x00030000 in bits 0x007F007F"
    PORT_SHORT = "DBGMCU_SR reads 0x00030003, asked for 0x00000000 in bits 0x00020000"
    NOT_VERIFIED = "port closed, protections not verified"

    def setUp(self):
        super().setUp()
        self.key = self.new_key("record")
        self.record = pathlib.Path(self.records) / f"{self.BOARD}-SN1-lock.txt"
        self.sig = pathlib.Path(f"{self.record}.sig")
        self.part()

    def new_key(self, name):
        """A signing key of this test's own; its public half is beside it as .pub."""
        key = os.path.join(self.tmp, name + ".pem")
        for args in (["genpkey", "-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256", "-out", key],
                     ["pkey", "-in", key, "-pubout", "-out", key + ".pub"]):
            subprocess.run(["openssl", *args], check=True, capture_output=True, stdin=subprocess.DEVNULL)
        return key

    def part(self, wrp=WRP_SET, hdp=HDP_SET, closed=False, noread=None):
        words = {self.WRP: wrp, self.HDP: hdp, self.UID: 0x00420031,
                 self.UID + 4: 0x3233510B, self.UID + 8: 0x36303532}
        with open(self.env["FAKE_MEM"], "w", encoding="utf-8") as f:
            json.dump({str(a): w.to_bytes(4, "little").hex() for a, w in words.items()}, f)
        for name, value in (("FAKE_AP1_LOCKED", "1" if closed else None), ("FAKE_NOREAD", noread)):
            self.env.pop(name, None)
            if value:
                self.env[name] = value

    def check(self, *extra, serial="SN1", key=None, pub=None):
        """One run; a key of "" is a run that names none."""
        key = self.key if key is None else key
        pub = self.key + ".pub" if pub is None else pub
        return self.make("lock-check", f"BOARD={self.BOARD}", "CM_FLASH_TOOL=pyocd",
                         f"CM_PROBE_SERIAL={serial}", f"CM_RECORD_DIR={self.records}",
                         *([f"LOCK_RECORD_KEY={key}"] if key else []),
                         *([f"LOCK_RECORD_PUBKEY={pub}"] if pub else []), *extra)

    def assert_refused(self, r, *words, absent=()):
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("lock-check: REFUSED.", r.stderr)
        for w in words:
            self.assertIn(w, r.stderr)
        for w in absent:
            self.assertNotIn(w, r.stdout + r.stderr)
        self.assertNotIn("the UDS is locked", r.stdout)

    def recorded(self, **run):
        """A signed record of a part whose two protections are set, then the port closed."""
        self.part()
        self.assert_refused(self.check(**run), "asked for")
        self.part(closed=True)

    def no_record(self):
        self.assertFalse(self.record.exists() or self.sig.exists())

    def test_a_closed_port_passes_on_the_record_of_this_part(self):
        self.recorded()
        r = self.check(key="")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("the UDS is locked", r.stdout)
        self.assertIn("0x00420031 0x3233510b 0x36303532", r.stdout)
        self.assertIn("cannot compare", r.stdout)
        self.assertIn("no register shows the hide level", r.stdout)
        self.assertTrue(self.record.exists() and self.sig.exists())

    def test_a_closed_port_with_no_record_is_not_verified(self):
        self.part(closed=True)
        self.assert_refused(self.check(), self.NOT_VERIFIED, "no signed record")
        self.recorded(key="")
        self.assert_refused(self.check(), self.NOT_VERIFIED, "no signed record")
        self.recorded()
        self.assert_refused(self.check(pub=""), self.NOT_VERIFIED, "LOCK_RECORD_PUBKEY=<pem>")

    def test_a_record_of_another_part_does_not_count(self):
        self.recorded(serial="SN2")
        self.assert_refused(self.check(), self.NOT_VERIFIED, "no signed record")
        for end in ("", ".sig"):
            shutil.copy(os.path.join(self.records, f"{self.BOARD}-SN2-lock.txt{end}"), f"{self.record}{end}")
        self.assert_refused(self.check(), self.NOT_VERIFIED, "is not of stm32h573i-dk with probe SN1")
        # The same probe's record of another board, signed by the same key.
        self.recorded()
        self.resign(self.record.read_text().replace(self.BOARD, "nucleo-h563zi"))
        self.assert_refused(self.check(), self.NOT_VERIFIED, "is not of stm32h573i-dk with probe SN1")

    def resign(self, text):
        """The record with another text, signed by the record's own key."""
        self.record.write_text(text)
        subprocess.run(["openssl", "pkeyutl", "-sign", "-rawin", "-inkey", self.key, "-in", self.record,
                        "-out", self.sig], check=True, stdin=subprocess.DEVNULL)

    def test_an_edited_record_does_not_count(self):
        self.part(wrp=self.WRP_OPEN)
        self.check()
        self.part(closed=True)
        text = self.record.read_text()
        edited = text.replace("WRP1R_CUR : 0xffffffff", "WRP1R_CUR : 0xfffffffe")
        self.assertNotEqual(edited, text)
        self.record.write_text(edited)
        self.assert_refused(self.check(), self.NOT_VERIFIED, "signature does not verify")
        # The result line is never taken: signed, but over a register that reads open.
        result = re.sub(r"(?m)^RESULT : .*$", "RESULT : protections set", text)
        self.assertNotEqual(result, text)
        self.resign(result)
        self.assert_refused(self.check(), self.NOT_VERIFIED, self.WRP_SHORT)
        for broken in (re.sub(r"(?m)^HDP1R_CUR : .*\n", "", edited), edited + "HDP1R_CUR : 0x00030000\n"):
            self.resign(broken)
            self.assert_refused(self.check(), self.NOT_VERIFIED, "HDP1R_CUR")
        self.recorded(key=self.new_key("other"))
        self.assert_refused(self.check(), self.NOT_VERIFIED, "signature does not verify")
        self.recorded()
        self.sig.unlink()
        self.assert_refused(self.check(), self.NOT_VERIFIED, "no signed record")

    def test_a_run_on_an_open_port_replaces_the_record(self):
        self.recorded()
        self.part(wrp=self.WRP_OPEN)
        self.assert_refused(self.check(), self.WRP_SHORT)
        self.assertIn("WRP1R_CUR : 0xffffffff\n", self.record.read_text())
        self.part(closed=True)
        self.assert_refused(self.check(), self.NOT_VERIFIED, self.WRP_SHORT)
        self.recorded()
        self.part()
        self.assert_refused(self.check(key=""), "keeps no record")
        self.no_record()
        self.part(closed=True)
        self.assert_refused(self.check(), self.NOT_VERIFIED)

    def test_a_run_that_cannot_sign_keeps_no_record(self):
        self.recorded()
        self.part()
        self.assert_refused(self.check(key=os.path.join(self.tmp, "none.pem")), "could not sign")
        self.no_record()

    def test_the_record_holds_the_part_and_no_key(self):
        self.recorded()
        text = self.record.read_text()
        for line in ("BOARD : stm32h573i-dk", "PROBE : SN1", "UID_31_0 : 0x00420031", "UID_63_32 : 0x3233510b",
                     "UID_95_64 : 0x36303532", "WRP1R_CUR : 0xfffffffe", "HDP1R_CUR : 0x00030000"):
            self.assertEqual(text.splitlines().count(line), 1, line)
        self.assertRegex(text, r"(?m)^TIME : \d{8}T\d{6}Z$")
        self.assertRegex(text, r"(?m)^RESULT : ")
        self.assertEqual(sorted(os.listdir(self.records)), [self.record.name, self.sig.name])
        self.assertNotIn("PRIVATE", text)

    def test_both_protections_set_leave_the_debug_port_as_the_last_step(self):
        r = self.check()
        self.assert_refused(r, self.PORT_SHORT, "product state is the last step", "Copy",
                            absent=("WRP1R_CUR reads", "HDP1R_CUR reads"))

    def test_an_open_part_is_refused_and_every_part_named(self):
        self.part(wrp=self.WRP_OPEN, hdp=self.HDP_OPEN)
        self.assert_refused(self.check(), self.WRP_SHORT, self.HDP_SHORT, self.PORT_SHORT,
                            absent=("last step",))

    def test_one_part_short_is_refused_and_named(self):
        for state, named, other in (({"wrp": self.WRP_OPEN}, self.WRP_SHORT, "HDP1R_CUR reads"),
                                    ({"hdp": self.HDP_OPEN}, self.HDP_SHORT, "WRP1R_CUR reads")):
            with self.subTest(state=state):
                self.part(**state)
                self.assert_refused(self.check(), named, self.PORT_SHORT, absent=(other, "last step"))

    def test_a_value_neither_locked_nor_open_is_refused(self):
        # A hide area short of tfw-boot's last sector, one that starts late, one that is longer.
        for hdp in (0x00020000, 0x00030001, 0x00040000, 0x007F007F):
            with self.subTest(hdp=hex(hdp)):
                self.recorded()
                self.part(hdp=hdp)
                self.assert_refused(self.check(), "unreadable", f"HDP1R_CUR reads 0x{hdp:08x}",
                                    absent=("asked for",))
                self.no_record()

    def test_an_unreadable_state_is_refused(self):
        for how in ("fail", "silent", "long"):
            for addr in (self.WRP, self.HDP, self.UID, self.UID + 8):
                with self.subTest(how=how, addr=hex(addr)):
                    self.recorded()
                    self.part(noread=f"{how}:{addr:#x}")
                    # A register with no answer is named by the read itself, and nothing is compared.
                    self.assert_refused(self.check(), "unreadable", absent=("asked for", "reads nothing"))
                    self.no_record()

    def test_a_port_state_that_cannot_be_read_is_refused(self):
        # Zero is no answer either: access port 0, which gave it, would read as locked.
        for how in ("fail", "silent", "zero", "long"):
            for closed in (False, True):
                with self.subTest(how=how, closed=closed):
                    self.part(closed=closed, noread=f"{how}:{self.SR:#x}")
                    self.assert_refused(self.check(), "debug port state not verifiable", absent=("asked for",))
                    self.no_record()

    def test_a_trustzone_on_part_is_refused_as_unreadable(self):
        for how in ("silent", "zero"):
            with self.subTest(how=how):
                self.part(wrp=self.WRP_OPEN, noread=f"{how}:{self.HDP:#x}")
                self.assert_refused(self.check(), "unreadable", "TrustZone", absent=("asked for",))
                self.no_record()

    def test_no_call_writes(self):
        with open(self.env["FAKE_MEM"], "rb") as f:
            mem = f.read()
        self.check()
        self.part(closed=True)
        self.assertEqual(self.check().returncode, 0)
        runs = [line.split(" -c ") for line in self.calls()]
        self.assertEqual([head for head, *_ in runs],
                         ["pyocd cmd -t stm32h573iitx -u SN1 -N", "pyocd cmd -t stm32h573iitx -u SN1",
                          "pyocd cmd -t stm32h573iitx -u SN1 -N"])
        # The one write is to access port 0's address register, in the debug port: no memory, no register of the part.
        self.assertEqual([runs[0][1:], runs[2][1:]], [self.PORT_READ] * 2)
        self.assertEqual(sorted(runs[1][1:]),
                         sorted(f"read32 0x{a:08X}" for a in (self.UID, self.UID + 4, self.UID + 8,
                                                              self.WRP, self.HDP)))
        with open(self.env["FAKE_MEM"], "rb") as f:
            self.assertEqual(f.read(), mem)

    def test_a_tool_with_no_register_read_is_refused(self):
        for extra in ("CM_FLASH_TOOL=stm32cubeprog", "CM_FLASH_TOOL=jlink", "CM_FLASH_TOOL="):
            with self.subTest(extra=extra):
                self.assert_refused(self.check(extra), "CM_FLASH_TOOL=pyocd")
        r = self.make("lock-check", f"BOARD={self.BOARD}", "CM_PROBE_SERIAL=SN1")
        self.assert_refused(r, "CM_FLASH_TOOL=pyocd")
        self.assertEqual(self.calls(), [])

    def test_probe_arguments_keep_their_refusal(self):
        self.assert_refused(self.check(serial=""), "Name the probe")
        self.assert_refused(self.check("CM_PROBE_ARGS=-e all"), "names an erase")
        # pyOCD runs a second command, a script or a project directory's Python.
        for args in ("-c 'write32 0x40022000 1'", "-xfile", "--comm=go", "--script=x.py", "-j .", "-O auto_unlock=1"):
            with self.subTest(args=args):
                self.assert_refused(self.check(f"CM_PROBE_ARGS={args}"))
        self.assert_refused(self.check("CM_PROBE_TARGET=stm32h573iitx -c go"), "CM_PROBE_TARGET")
        self.assertEqual(self.calls(), [])
        self.assert_refused(self.check("CM_PROBE_ARGS=-f 1000000"), "last step")

    def test_a_missing_tool_fails(self):
        os.remove(os.path.join(self.bin, "pyocd"))
        r = self.check()
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("pyocd is not on PATH", r.stderr)

    def test_a_caller_sets_no_expected_value(self):
        for extra in ("CM_LOCK_PARTS=WRP=WRP1R_CUR:0x0:0x0:0x1", "CM_LOCK_PARTS=", "CM_LOCK_PORT=0x20000000:0:0",
                      "CM_LOCK_UID=", "CM_PYOCD_OB_REGS=WRP1R_CUR=0x20000000", "BOOT_SECTION=8192",
                      "BOOT_BASE=0x08002000", "CM_FLASH_BASE=0x08002000"):
            with self.subTest(extra=extra):
                self.assert_refused(self.check(extra), extra.split("=")[0])
        with mock.patch.dict(self.env, {"CM_LOCK_PARTS": "WRP=WRP1R_CUR:0x0:0x0:0x1"}):
            self.assert_refused(self.check("-e"), "CM_LOCK_PARTS")
            self.assertEqual(self.calls(), [])
            # Without -e the profile's own value holds.
            self.assert_refused(self.check(), self.PORT_SHORT)

    def test_a_key_is_a_file_name_and_never_make_text(self):
        out = os.path.join(self.tmp, "ran")
        for name in ("LOCK_RECORD_KEY", "LOCK_RECORD_PUBKEY"):
            for text in (f"$(shell touch {out})", f"x; touch {out}", f"$$(touch {out})"):
                with self.subTest(name=name, text=text):
                    self.part(closed=name.endswith("PUBKEY"))
                    self.assert_refused(self.check(f"{name}={text}", key="", pub=""))
                    self.assertFalse(os.path.exists(out))

    def test_no_run_prints_the_key(self):
        with open(self.key, encoding="utf-8") as f:
            body = [line for line in f.read().splitlines() if not line.startswith("-----")]
        r = self.check()
        for line in body:
            self.assertNotIn(line, r.stdout + r.stderr)

    def test_boot_provision_uds_stays_refused(self):
        build = os.path.join(self.tmp, "build")
        r = self.make("boot-provision-uds", f"BOARD={self.BOARD}", "CM_FLASH_TOOL=pyocd", "CM_PROBE_SERIAL=SN1",
                      f"BUILD_DIR={build}", f"BENCH_KEY={self.tmp}/none.pem", f"BOOT_PUBKEY={self.key}.pub")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("boot-provision-uds: REFUSED. stm32h573i-dk has no lock check yet that", r.stderr)
        self.assertFalse(os.path.exists(build))
        self.assertEqual(self.calls(), [])


if __name__ == "__main__":
    unittest.main()
