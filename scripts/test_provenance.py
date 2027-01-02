#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# `make provenance-one`'s fwhash_sha256 is the device's measurement: SHA-256
# over [base, base + image_len) of the board's application region (base 0 on
# AVR, the slot's base on mps2-an505), a gap read as erased flash (0xFF).
#
# The manifest is built by the real recipe in mk/release.mk, run by make over a
# fixture HEX. Only the toolchain is stood in for (`-o` keeps make from
# rebuilding the image, ARCH_SIZE/ARCH_CC/ARCH_RAM_USED answer for the ELF,
# STACK_CHECK=0 because the stand-in ELF holds no code and so no stack path;
# scripts/test_avr_stack_depth.py tests the stack check), because the field under test comes from the HEX alone and this runs where
# there is no avr-gcc or arm-none-eabi-gcc.

import hashlib
import importlib.util
import json
import os
import shutil
import subprocess
import tempfile
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
_ROOT = os.path.dirname(_HERE)


def _load(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(_HERE, name + ".py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


fwhash = _load("fwhash")
# The fixture with a gap and its literal, the same pair test_boot_measure.c's
# test_the_fixed_image_measures_to_the_literal_fwhash_pins measures through
# tfw_boot_measure itself.
_pinned = _load("test_fwhash")
GAP_HEX = _pinned.FIXED_HEX
GAP_MEASUREMENT = _pinned.FIXED_MEASUREMENT
# What the manifest said for GAP_HEX before: objcopy -O binary's 0x00-filled file.
GAP_OLD_MANIFEST = _pinned.ZERO_GAP_MEASUREMENT

# 0x0000-0x001F: 00..1F, no gap. image_len 0x20.
NO_GAP_HEX = """\
:10000000000102030405060708090A0B0C0D0E0F78
:10001000101112131415161718191A1B1C1D1E1F68
:00000001FF
"""
NO_GAP_MEASUREMENT = "630dcd2966c4336691125448bbb25b4ff412a49c732db2c8abc1b8581bd710dd"

FAKE_SIZE = """#!/bin/sh
printf '   text\\t   data\\t    bss\\t    dec\\t    hex\\tfilename\\n'
printf '    100\\t      2\\t      0\\t    102\\t     66\\t%s\\n' "$3"
"""
FAKE_CC = """#!/bin/sh
echo 0.0.0-fake
"""
# provenance-one converts nothing: one run of objcopy fails and
# leaves a file that provenance() looks for.
FAKE_OBJCOPY = """#!/bin/sh
: > "$0.ran"
exit 1
"""
# FW_HEX_FLAGS (mk/firmware.mk), as the HEX's rule records its command.
HEX_FLAGS = "-O ihex -R .eeprom"


def write_pair(target, objcopy, elf=None, hex_=None, flags=HEX_FLAGS):
    """The record the HEX's rule leaves for the pair (FW_HEX_PAIR,
    mk/firmware.mk): target's own files, or the elf and hex_ bytes."""
    if elf is None:
        with open(target + ".elf", "rb") as f:
            elf = f.read()
    if hex_ is None:
        with open(target + ".hex", "rb") as f:
            hex_ = f.read()
    with open(target + ".pair", "w", encoding="ascii") as f:
        f.write(" ".join(hashlib.sha256(b).hexdigest() for b in
                         (elf, hex_, f"{objcopy} {flags}\n".encode())) + "\n")


# The tier each measured board ships, which names the manifest. The 328P is
# element-only and refuses CRYPTO=soft.
TIERS = {"atmega328p": "atecc608a", "mps2-an505": "soft", "mps2-an500": "soft",
         "frdm-imx95-m7": "soft", "stm32h573i-dk": "soft",
         "rp2350-pico2w": "soft", "nrf54l15-dk": "soft", "frdm-mcxn947": "soft"}


def build_manifest(hex_text, board="atmega328p", *make_vars):
    """Run mk/release.mk's provenance-one over hex_text, with board's real
    profile.mk at the tier it ships and any make_vars (BOOT_AB=1):
    (manifest, release .bin)."""
    tier = TIERS[board]
    with tempfile.TemporaryDirectory() as tmp:
        target = os.path.join(tmp, "fw")
        # The ELF first: a build converts the ELF it linked, so its HEX is
        # never the older file (provenance-one refuses that pair).
        with open(target + ".elf", "wb") as f:
            f.write(b"\x7fELF not an image")
        with open(target + ".hex", "w", encoding="ascii") as f:
            f.write(hex_text)
        write_pair(target, os.path.join(tmp, "objcopy"))
        run = provenance(tmp, target, board, *make_vars)
        if run.returncode != 0:
            raise AssertionError(f"make provenance-one: rc={run.returncode}\n"
                                 f"{run.stdout}{run.stderr}")
        rel = os.path.join(tmp, "release")
        with open(os.path.join(rel, f"{board}-{tier}.json"), encoding="utf-8") as f:
            manifest = json.load(f)
        with open(os.path.join(rel, f"{board}-{tier}.bin"), "rb") as f:
            return manifest, f.read()


def provenance(tmp, target, board="atmega328p", *make_vars):
    """make provenance-one over target's .elf and .hex, with the fake size,
    compiler and objcopy in tmp, publishing into tmp/release."""
    tools = {}
    for name, body in (("size", FAKE_SIZE), ("cc", FAKE_CC), ("objcopy", FAKE_OBJCOPY)):
        tools[name] = os.path.join(tmp, name)
        with open(tools[name], "w", encoding="ascii") as f:
            f.write(body)
        os.chmod(tools[name], 0o755)
    run = subprocess.run(
        ["make", "-s", "--no-print-directory", "-C", _ROOT,
         "-o", target + ".elf", "-o", target + ".hex",
         "provenance-one", f"BOARD={board}", f"CRYPTO={TIERS[board]}",
         f"TARGET={target}", f"REL_DIR={os.path.join(tmp, 'release')}",
         "SOURCE_COMMIT=0000000",
         f"ARCH_SIZE={tools['size']}", f"ARCH_CC={tools['cc']}",
         f"ARCH_OBJCOPY={tools['objcopy']}",
         "ARCH_RAM_USED=echo 7", "STACK_CHECK=0", *make_vars],
        capture_output=True, text=True, check=False)
    if os.path.exists(tools["objcopy"] + ".ran"):
        raise AssertionError(f"provenance-one ran objcopy\n{run.stdout}{run.stderr}")
    return run


def make_value(board, var, *make_vars):
    """The value make gives var for board's real profile.mk and make_vars,
    as the build would use it; nothing is built."""
    run = subprocess.run(
        ["make", "-s", "--no-print-directory", "-C", _ROOT, f"BOARD={board}",
         *make_vars, "--eval", f"tfw-print-value: ; @echo '$({var})'",
         "tfw-print-value"],
        capture_output=True, text=True, check=False)
    if run.returncode != 0:
        raise AssertionError(f"make {var}: rc={run.returncode}\n{run.stdout}{run.stderr}")
    return run.stdout


class ProvenanceMeasurement(unittest.TestCase):
    def test_a_gap_is_measured_as_the_device_measures_it(self):
        m, image = build_manifest(GAP_HEX)
        self.assertEqual(m["fwhash_sha256"], GAP_MEASUREMENT)
        # The release .bin, which make suit-tbs reads, is the measured image.
        self.assertEqual(hashlib.sha256(image).hexdigest(), GAP_MEASUREMENT)
        self.assertEqual(image[0x10:0x100], b"\xff" * 0xF0)
        self.assertEqual(m["fwhash_sha256"], fwhash.measure(GAP_HEX)[0].hex())
        self.assertNotEqual(m["fwhash_sha256"], GAP_OLD_MANIFEST)
        self.assertEqual(m["image_len"], 0x120)

    def test_an_image_without_a_gap_keeps_its_manifest_hash(self):
        m, _ = build_manifest(NO_GAP_HEX)
        # objcopy -O binary's file for this image is these bytes, so the
        # manifest of an image without a gap does not move.
        self.assertEqual(hashlib.sha256(bytes(range(0x20))).hexdigest(), NO_GAP_MEASUREMENT)
        self.assertEqual(m["fwhash_sha256"], NO_GAP_MEASUREMENT)
        self.assertEqual(m["image_len"], 0x20)

    def test_the_other_fields_are_unchanged(self):
        m, _ = build_manifest(NO_GAP_HEX)
        self.assertEqual(list(m), [
            "board", "arch", "crypto_tier", "mcu", "f_cpu_hz", "version",
            "source_commit", "compiler", "toolchain", "flash_bytes", "ram_bytes",
            "elf_sha256", "hex_sha256", "reproducible", "image_len",
            "fwhash_sha256", "note"])
        self.assertEqual(m["hex_sha256"], hashlib.sha256(NO_GAP_HEX.encode()).hexdigest())
        self.assertEqual((m["flash_bytes"], m["ram_bytes"]), (102, 7))

    def test_the_note_names_the_measured_image(self):
        m, _ = build_manifest(NO_GAP_HEX)
        self.assertIn("the measurement tfw-boot takes", m["note"])
        self.assertIn("[base, base + image_len)", m["note"])
        self.assertIn("(0 on this board)", m["note"])
        self.assertIn("read as 0xFF", m["note"])
        self.assertNotIn("application binary", m["note"])

    def test_a_malformed_hex_writes_no_manifest(self):
        with self.assertRaises(AssertionError):
            build_manifest(GAP_HEX.replace(":00000001FF\n", ""))


class ProvenanceSnapshot(unittest.TestCase):
    """A version 1 or 2 build holds no image lock, so
    another build of the image directory can replace the ELF or the HEX
    while provenance-one reads them; the manifest's fields are one build's."""

    ELF = b"\x7fELF this build's"

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = self._tmp.name
        self.addCleanup(self._tmp.cleanup)
        self.target = os.path.join(self.tmp, "fw")
        self.rel = os.path.join(self.tmp, "release")
        with open(self.target + ".elf", "wb") as f:
            f.write(self.ELF)
        with open(self.target + ".hex", "w", encoding="ascii") as f:
            f.write(NO_GAP_HEX)
        self.objcopy = os.path.join(self.tmp, "objcopy")
        write_pair(self.target, self.objcopy)

    def _refused(self, *make_vars):
        run = provenance(self.tmp, self.target, "atmega328p", *make_vars)
        self.assertNotEqual(run.returncode, 0)
        self.assertIn("are not one build's image", run.stdout + run.stderr)
        self.assertEqual([n for n in os.listdir(self.rel) if not n.startswith(".")], [])

    def test_a_provisioning_image_publishes_nothing(self):
        # The pair is one provenance-one publishes without PROVISION=1
        # (test_the_recorded_pair_publishes).
        run = provenance(self.tmp, self.target, "atmega328p", "PROVISION=1")
        self.assertNotEqual(run.returncode, 0)
        self.assertIn("a provisioning image is not for release", run.stderr)
        self.assertFalse(os.path.exists(self.rel))

    def test_every_field_is_read_from_one_snapshot(self):
        # The measurement step is where the other build lands: it replaces
        # both files as provenance-one reads the HEX.
        hook = os.path.join(self.tmp, "fwhash")
        with open(hook, "w", encoding="ascii") as f:
            f.write(f"""#!/bin/sh
printf 'another build' > '{self.target}.elf'
printf ':00000001FF\\n' > '{self.target}.hex'
exec python3 -B '{os.path.join(_HERE, "fwhash.py")}' "$@"
""")
        os.chmod(hook, 0o755)
        run = provenance(self.tmp, self.target, "atmega328p", "FWHASH=" + hook)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        with open(os.path.join(self.rel, "atmega328p-atecc608a.json"), encoding="utf-8") as f:
            m = json.load(f)
        self.assertEqual(m["elf_sha256"], hashlib.sha256(self.ELF).hexdigest())
        self.assertEqual(m["hex_sha256"], hashlib.sha256(NO_GAP_HEX.encode()).hexdigest())
        self.assertEqual(m["fwhash_sha256"], NO_GAP_MEASUREMENT)

    def test_an_elf_newer_than_its_hex_publishes_nothing(self):
        # Another build linked a new ELF after this one's HEX was written.
        st = os.stat(self.target + ".hex")
        os.utime(self.target + ".elf", ns=(st.st_atime_ns, st.st_mtime_ns + 10**9))
        self._refused()

    def test_a_pair_the_conversion_did_not_record_publishes_nothing(self):
        # Another build wrote the ELF or the HEX and
        # both files are stable, so neither their times nor a change while
        # they are copied tells; the record of the conversion does, and an ELF
        # that converts to the same HEX is still another ELF.
        gap = GAP_HEX.encode()
        for name, pair in (("another ELF", {"elf": b"\x7fELF another build's"}),
                           ("another HEX", {"hex_": gap}),
                           ("other flags", {"flags": HEX_FLAGS + " --gap-fill 0"})):
            with self.subTest(name):
                write_pair(self.target, self.objcopy, **pair)
                self._refused()
                # The next make finds no record and converts the ELF again.
                self.assertFalse(os.path.exists(self.target + ".pair"))

    def test_no_record_or_a_malformed_one_publishes_nothing(self):
        with open(self.target + ".pair", encoding="ascii") as f:
            good = f.read()
        for name, text in (("missing", None), ("empty", ""), ("cut", good[:-9]),
                           ("a second line", good + good)):
            with self.subTest(name):
                if text is None:
                    os.unlink(self.target + ".pair")
                else:
                    with open(self.target + ".pair", "w", encoding="ascii") as f:
                        f.write(text)
                self._refused()

    def test_the_recorded_pair_publishes(self):
        # The control of the refusals above: the same files, their own record.
        run = provenance(self.tmp, self.target)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        with open(os.path.join(self.rel, "atmega328p-atecc608a.json"), encoding="utf-8") as f:
            self.assertEqual(json.load(f)["elf_sha256"], hashlib.sha256(self.ELF).hexdigest())


class SlotBoard(unittest.TestCase):
    """mps2-an505: the application slot at 0x38000000, nothing at flash 0. The
    region comes from its profile.mk (FWHASH_BASE, FWHASH_SIZE), as the boot
    HAL reads it: tfw_boot_measure_from over TFW_APP_REGION_BASE."""

    def test_a_slot_image_measures_from_the_slot_base(self):
        m, image = build_manifest(_pinned.SLOT_HEX, "mps2-an505")
        self.assertEqual(m["fwhash_sha256"], GAP_MEASUREMENT)
        self.assertEqual(m["image_len"], 0x120)
        self.assertEqual(hashlib.sha256(image).hexdigest(), GAP_MEASUREMENT)
        self.assertIn("(0x38000000 on this board)", m["note"])
        self.assertEqual((m["arch"], m["f_cpu_hz"]), ("cortex-m", 20000000))

    def test_a_record_outside_the_slot_writes_no_manifest(self):
        for text in (_pinned.BOOT_REGION_HEX, _pinned.PAST_SLOT_HEX, GAP_HEX):
            with self.subTest(text=text), self.assertRaises(AssertionError):
                build_manifest(text, "mps2-an505")

    def test_an_avr_board_refuses_a_slot_image(self):
        with self.assertRaises(AssertionError):
            build_manifest(_pinned.SLOT_HEX)


class _SlotAfterBoot:
    """A board with tfw-boot's 32 KiB at flash 0 and the application slot
    after it at 0x8000 (TFW_APP_REGION_BASE in its board_profile.h). Measured
    from flash 0 the manifest is not the device's measurement, and without
    F_CPU it is not JSON. A subclass names BOARD, F_CPU (TFW_CM_CPU_HZ) and
    the record one byte past its slot."""

    # FIXED_HEX at 0x8000, through an extended segment address record (0x0800).
    SLOT_HEX = ":020000020800F4\n" + GAP_HEX

    def test_a_slot_image_measures_from_the_slot_base(self):
        m, image = build_manifest(self.SLOT_HEX, self.BOARD)
        self.assertEqual(m["fwhash_sha256"], GAP_MEASUREMENT)
        self.assertEqual(m["image_len"], 0x120)
        self.assertEqual(hashlib.sha256(image).hexdigest(), GAP_MEASUREMENT)
        self.assertIn("(0x00008000 on this board)", m["note"])
        self.assertEqual((m["arch"], m["f_cpu_hz"]), ("cortex-m", self.F_CPU))

    def test_a_record_outside_the_slot_writes_no_manifest(self):
        # GAP_HEX is tfw-boot's region at flash 0.
        for text in (GAP_HEX, self.PAST_SLOT_HEX):
            with self.subTest(text=text), self.assertRaises(AssertionError):
                build_manifest(text, self.BOARD)


class SlotBoardAN500(_SlotAfterBoot, unittest.TestCase):
    """mps2-an500: the slot at 0x8000, or 0x40000 with BOOT_AB=1."""

    BOARD = "mps2-an500"
    F_CPU = 25000000
    # One byte at 0x28000, the first past the 128 KiB slot.
    PAST_SLOT_HEX = ":020000022800D4\n:01000000AA55\n:00000001FF\n"
    # FIXED_HEX at 0x40000, the primary slot with BOOT_AB=1.
    AB_SLOT_HEX = ":020000040004F6\n" + GAP_HEX

    def test_the_ab_primary_slot_measures_from_its_base(self):
        m, _ = build_manifest(self.AB_SLOT_HEX, self.BOARD, "BOOT_AB=1")
        self.assertEqual(m["fwhash_sha256"], GAP_MEASUREMENT)
        self.assertIn("(0x00040000 on this board)", m["note"])


# FIXED_HEX's records at offset 0x8000 of a 64 KiB segment: the same bytes at
# a slot that follows a 32 KiB tfw-boot region, so the same measurement.
SLOT_8000_HEX = """\
:10800000000102030405060708090A0B0C0D0E0FF8
:108100005A5B58595E5F5C5D5253505156575455F7
:108110004A4B48494E4F4C4D4243404146474445E7
:00000001FF
"""


class LowSlotBoards(unittest.TestCase):
    """The Cortex-M boards of #206: tfw-boot holds the first 32 KiB of flash and
    the 128 KiB application slot follows it, TFW_APP_REGION_BASE and
    TFW_APP_REGION_SIZE in each board_profile.h. Each profile.mk names that
    region (FWHASH_BASE, FWHASH_SIZE), so the manifest measures from the slot's
    base as tfw-boot does, not from flash 0."""

    # board, the slot base the note names, TFW_CM_CPU_HZ, FIXED_HEX's bytes at
    # that base, a byte in tfw-boot's region below it, the first byte past the
    # slot.
    BOARDS = (
        ("stm32h573i-dk", "0x08008000", 64000000, ":020000040800F2\n" + SLOT_8000_HEX,
         ":020000040800F2\n:01000000AA55\n:00000001FF\n",
         ":020000040802F0\n:01800000AAD5\n:00000001FF\n"),
        ("rp2350-pico2w", "0x10008000", 12000000, ":020000041000EA\n" + SLOT_8000_HEX,
         _pinned.BOOT_REGION_HEX,
         ":020000041002E8\n:01800000AAD5\n:00000001FF\n"),
        ("nrf54l15-dk", "0x00008000", 128000000, ":020000040000FA\n" + SLOT_8000_HEX,
         ":020000040000FA\n:01000000AA55\n:00000001FF\n",
         ":020000040002F8\n:01800000AAD5\n:00000001FF\n"),
        ("frdm-mcxn947", "0x10008000", 12000000, ":020000041000EA\n" + SLOT_8000_HEX,
         _pinned.BOOT_REGION_HEX,
         ":020000041002E8\n:01800000AAD5\n:00000001FF\n"),
    )

    def test_a_slot_image_measures_from_the_slot_base(self):
        for board, base, hz, slot_hex, _, _ in self.BOARDS:
            with self.subTest(board=board):
                m, image = build_manifest(slot_hex, board)
                self.assertEqual(m["fwhash_sha256"], GAP_MEASUREMENT)
                self.assertEqual(m["image_len"], 0x120)
                self.assertEqual(hashlib.sha256(image).hexdigest(), GAP_MEASUREMENT)
                self.assertIn(f"({base} on this board)", m["note"])
                self.assertEqual((m["arch"], m["f_cpu_hz"]), ("cortex-m", hz))

    def test_a_record_outside_the_slot_writes_no_manifest(self):
        for board, _, _, _, boot_hex, past_hex in self.BOARDS:
            for text in (boot_hex, past_hex):
                with self.subTest(board=board, text=text), self.assertRaises(AssertionError):
                    build_manifest(text, board)


# frdm-imx95-m7's application region, 192 KiB from ITCM 0 (#1440 slice 8,
# AHAB alone): one byte at its base, its last byte, 0x0002FFFF, and the first
# byte past it, 0x00030000.
ITCM_BASE_HEX = ":01000000AA55\n:00000001FF\n"
ITCM_LAST_HEX = ":020000040002F8\n:01FFFF00AA57\n:00000001FF\n"
ITCM_PAST_HEX = ":020000040003F7\n:01000000AA55\n:00000001FF\n"


class ItcmSlotBoard(unittest.TestCase):
    """frdm-imx95-m7: the application at the M7's ITCM base, 0x00000000, where
    the System Manager starts the boot container's M7 image (AHAB alone, #1440
    slice 8; no tfw-boot region). Its profile.mk sets FWHASH_BASE, FWHASH_SIZE
    and F_CPU as board_profile.h's TFW_APP_REGION_BASE, TFW_APP_REGION_SIZE
    and TFW_CM_CPU_HZ (#49). IMX_BOOT=1 (#473) is the same layout without the
    remoteproc resource table."""

    def test_an_image_measures_from_the_itcm_base(self):
        m, image = build_manifest(GAP_HEX, "frdm-imx95-m7")
        self.assertEqual(m["fwhash_sha256"], GAP_MEASUREMENT)
        self.assertEqual(m["image_len"], 0x120)
        self.assertEqual(hashlib.sha256(image).hexdigest(), GAP_MEASUREMENT)
        self.assertIn("(0x00000000 on this board)", m["note"])
        self.assertEqual((m["arch"], m["f_cpu_hz"]), ("cortex-m", 800000000))

    def test_an_imx_boot_image_measures_from_the_itcm_base(self):
        # IMX_BOOT=1 (#473): the boot container's image, linked at ITCM 0.
        with tempfile.TemporaryDirectory() as build_dir:
            m, image = build_manifest(ITCM_BASE_HEX, "frdm-imx95-m7",
                                      "IMX_BOOT=1", "BUILD_DIR=" + build_dir)
        self.assertIn("(0x00000000 on this board)", m["note"])
        self.assertEqual(m["image_len"], 1)
        self.assertEqual(m["fwhash_sha256"], hashlib.sha256(image).hexdigest())

    def test_imx_boot_in_the_default_build_dir_is_refused(self):
        # make tracks no flag: build/ would reuse the ELF with the resource table.
        with self.assertRaisesRegex(AssertionError, "IMX_BOOT=1.*BUILD_DIR"):
            build_manifest(ITCM_BASE_HEX, "frdm-imx95-m7", "IMX_BOOT=1")

    def test_imx_boot_in_the_default_build_dir_is_refused_however_spelled(self):
        # The guard compares paths, not strings: a trailing slash is build/.
        for d in ("build/", "./build", "build//", os.path.join(_ROOT, "build")):
            with self.subTest(build_dir=d):
                with self.assertRaisesRegex(AssertionError, "IMX_BOOT=1.*BUILD_DIR"):
                    build_manifest(ITCM_BASE_HEX, "frdm-imx95-m7",
                                   "IMX_BOOT=1", "BUILD_DIR=" + d)

    def test_an_image_measures_to_the_end_of_its_region_and_no_further(self):
        # FWHASH_SIZE is FLASH_BUDGET, the 192 KiB the image is linked into
        # (__tfw_text_size): the region is [0, 0x30000) in both modes.
        with tempfile.TemporaryDirectory() as build_dir:
            for make_vars in ((), ("IMX_BOOT=1", "BUILD_DIR=" + build_dir)):
                with self.subTest(make_vars=make_vars):
                    m, image = build_manifest(ITCM_LAST_HEX, "frdm-imx95-m7", *make_vars)
                    self.assertEqual(m["image_len"], 196608)
                    self.assertEqual(m["fwhash_sha256"], hashlib.sha256(image).hexdigest())
                    with self.assertRaises(AssertionError):
                        build_manifest(ITCM_PAST_HEX, "frdm-imx95-m7", *make_vars)

    def test_imx_boot_other_than_0_or_1_is_refused(self):
        # A typo must not build the image with the resource table silently.
        for v in ("yes", "true", "2"):
            with self.subTest(imx_boot=v):
                with self.assertRaisesRegex(AssertionError, "IMX_BOOT is 0 or 1"):
                    build_manifest(ITCM_BASE_HEX, "frdm-imx95-m7",
                                   "IMX_BOOT=" + v)

    def test_the_application_links_at_the_itcm_base(self):
        # The linker's text base, not only the measurement's: the System
        # Manager starts the container's M7 image from the vector at ITCM 0.
        with tempfile.TemporaryDirectory() as build_dir:
            for make_vars in ((), ("IMX_BOOT=1", "BUILD_DIR=" + build_dir)):
                with self.subTest(make_vars=make_vars):
                    flags = make_value("frdm-imx95-m7", "ARCH_FW_PLACEMENT_LDFLAGS", *make_vars)
                    self.assertIn("--defsym=__tfw_text_base=0x00000000 ", flags)
                    self.assertIn("--defsym=__tfw_text_size=196608 ", flags)

    def test_no_tfw_boot_region_is_reserved(self):
        # AHAB alone: no BOOT_* geometry, so no boot placement or load limit.
        for name in ("BOOT_SECTION", "BOOT_BASE", "BOOT_BUDGET"):
            with self.subTest(name=name):
                self.assertEqual(make_value("frdm-imx95-m7", name).strip(), "")

    def test_imx_boot_and_the_slot_image_never_share_a_directory(self):
        # make tracks no flag: in one BUILD_DIR the ELF linked for the other
        # mode would be reused, so IMX_BOOT=1 names its own FW_DIR.
        with tempfile.TemporaryDirectory() as d:
            slot = make_value("frdm-imx95-m7", "FW_DIR", "BUILD_DIR=" + d).strip()
            imx = make_value("frdm-imx95-m7", "FW_DIR", "IMX_BOOT=1", "BUILD_DIR=" + d).strip()
            off = make_value("frdm-imx95-m7", "FW_DIR", "IMX_BOOT=0", "BUILD_DIR=" + d).strip()
        self.assertNotEqual(slot, imx)
        self.assertTrue(imx.endswith("-imxboot"), imx)
        self.assertEqual(slot, d + "/frdm-imx95-m7/soft")
        self.assertEqual(off, slot)

    def test_imx_boot_with_a_row_feature_keeps_its_own_directory(self):
        # A row feature names the directory too: with one on, IMX_BOOT=1
        # still links into a directory of its own.
        with tempfile.TemporaryDirectory() as d:
            row = make_value("frdm-imx95-m7", "FW_DIR", "PWM=1", "BUILD_DIR=" + d).strip()
            imx = make_value("frdm-imx95-m7", "FW_DIR", "PWM=1", "IMX_BOOT=1",
                             "BUILD_DIR=" + d).strip()
        self.assertNotEqual(row, imx)
        self.assertIn("-imxboot", imx)

    def test_imx_boot_adds_no_shared_build_setting(self):
        # The -imxboot directory comes from the board's own BOARD_FEATURES_ON,
        # so no setting outside the board names it.
        with tempfile.TemporaryDirectory() as d:
            extra = make_value("frdm-imx95-m7", "BOARD_DIR_SUFFIX", "IMX_BOOT=1",
                               "BUILD_DIR=" + d).strip()
        self.assertEqual(extra, "")

    # remoteproc is development-only, so the
    # boot container's image (IMX_BOOT=1) carries no resource table.
    @unittest.skipUnless(shutil.which("arm-none-eabi-gcc") and shutil.which("arm-none-eabi-readelf"),
                         "no Arm cross toolchain (arm-none-eabi-gcc, arm-none-eabi-readelf): CI runs it")
    def test_imx_boot_links_no_resource_table(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(resource_table_size("IMX_BOOT=1", "BUILD_DIR=" + d), 0)

    @unittest.skipUnless(shutil.which("arm-none-eabi-gcc") and shutil.which("arm-none-eabi-readelf"),
                         "no Arm cross toolchain (arm-none-eabi-gcc, arm-none-eabi-readelf): CI runs it")
    def test_the_slot_image_keeps_its_resource_table(self):
        # The default image is the development one remoteproc loads.
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(resource_table_size("BUILD_DIR=" + d), 16)

    def test_imx_boot_compiles_no_resource_table_source(self):
        # The source list behind both ELF tests, checked without a toolchain.
        rsc = "src/hal/cortex-m/imx95/rsc_table.c"
        with tempfile.TemporaryDirectory() as d:
            slot = make_value("frdm-imx95-m7", "FW_SRCS", "BUILD_DIR=" + d).split()
            imx = make_value("frdm-imx95-m7", "FW_SRCS", "IMX_BOOT=1", "BUILD_DIR=" + d).split()
        self.assertIn(rsc, slot)
        self.assertNotIn(rsc, imx)


def resource_table_size(*make_vars):
    """The size of .resource_table in the ELF a real `make firmware` links for
    frdm-imx95-m7 with make_vars; 0 if the section is absent."""
    run = subprocess.run(
        ["make", "-s", "--no-print-directory", "-C", _ROOT, "BOARD=frdm-imx95-m7",
         *make_vars, "firmware"],
        capture_output=True, text=True, check=False)
    if run.returncode != 0:
        raise AssertionError(f"make firmware: rc={run.returncode}\n{run.stdout[-4000:]}{run.stderr[-4000:]}")
    elf = os.path.join(_ROOT, make_value("frdm-imx95-m7", "TARGET", *make_vars).strip() + ".elf")
    out = subprocess.run(["arm-none-eabi-readelf", "-S", "-W", elf],
                         capture_output=True, text=True, check=True).stdout
    for line in out.splitlines():
        fields = line.replace("[ ", "[").split()
        if len(fields) > 5 and fields[1] == ".resource_table":
            return int(fields[5], 16)
    return 0


if __name__ == "__main__":
    unittest.main()
