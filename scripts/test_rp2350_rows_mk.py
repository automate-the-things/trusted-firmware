#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""The Pico 2 W's firmware rows as mk/firmware.mk selects them (row rp2350,
#429): each row's image directory is one word; the default row links the I2C
bus, the converter, PWM, the tone and the RP2350's flash EEPROM with tfw-boot's
flash helper; the PERIPH=0 row links the core hal_eeprom.c, which keeps
ota_ctl.c's and app_runner.c's entry points, and no flash helper. The I2C=0
and PERIPH=0 rows drop their -D switch (TFW_CM_I2C, TFW_CM_PERIPH) and the
sources it names: the I2C bus for bus_none.c, and PWM and the tone. No row,
and no tfw-boot beside one, links the write of the device secret's OTP page or
the generator it draws from. The ETH=1 rows, one for a W5500 and one for a
W5100, link the W5x00 link, that chip's file and SPI0's driver pl022.c; no
other row links any of the three. The AVR
gate does not hold rp2350, so `make flash` refuses no row.
Make variables and recipes only: nothing is compiled, so no cross toolchain is
needed."""

import importlib.util
import os
import subprocess
import tempfile
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

PRINT = "tfw-print-%: ; @echo $($*)"
BOARD = ("BOARD=rp2350-pico2w", "CRYPTO=soft")

SOC_EEPROM = "src/hal/cortex-m/rp2350/hal_eeprom.c"
CORE_EEPROM = "src/hal/cortex-m/hal_eeprom.c"
FLASH_HELPER = ("boot/hal/cortex-m/rp2350/rp_flash.c",
                "boot/hal/cortex-m/rp2350/rp_flash_rom.c",
                "boot/hal/cortex-m/rp2350/rp_rom_lookup.c")
DEFAULT_PERIPHS = ("src/hal/cortex-m/rp2350/hal_bus.c", "src/caps/bus.c",
                   "src/hal/cortex-m/rp2350/hal_adc.c", "src/caps/analog.c",
                   "src/hal/cortex-m/rp2350/hal_pwm.c", "src/caps/pwm.c",
                   "src/hal/cortex-m/rp2350/hal_tone.c", "src/caps/tone.c",
                   SOC_EEPROM, *FLASH_HELPER)


def var(name, *args):
    p = subprocess.run(
        ["make", "-s", "--no-print-directory", "--eval", PRINT, "tfw-print-" + name,
         *BOARD, *args],
        cwd=REPO, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, check=False)
    if p.returncode != 0:
        raise AssertionError(f"make print {name}: {p.stderr}")
    return p.stdout.strip(), p.stderr


class Rp2350RowDirectory(unittest.TestCase):

    def test_each_row_is_one_directory_word(self):
        for row, suffix in (((), "soft-i2c-analog-pwm-tone-eeprom"),
                            (("I2C=0",), "soft-analog-pwm-tone-eeprom"),
                            (("PERIPH=0",), "soft-i2c"),
                            (("I2C=0", "PERIPH=0"), "soft"),
                            (("ETH=1",), "soft-eth-w5500-i2c-analog-pwm-tone-eeprom"),
                            (("ETH=1", "ETH_CHIP=w5100"),
                             "soft-eth-w5100-i2c-analog-pwm-tone-eeprom")):
            with self.subTest(row=row):
                fw_dir, err = var("FW_DIR", *row)
                self.assertEqual(fw_dir, "build/rp2350-pico2w/" + suffix)
                self.assertNotIn("overriding recipe", err)


class Rp2350EepromSelection(unittest.TestCase):

    def srcs(self, *row):
        return var("FW_SRCS", *row)[0].split()

    def test_rows_without_the_eeprom_link_the_core_copy_and_no_flash_helper(self):
        for row in (("PERIPH=0",), ("I2C=0", "PERIPH=0")):
            with self.subTest(row=row):
                srcs = self.srcs(*row)
                self.assertIn(CORE_EEPROM, srcs)
                self.assertNotIn(SOC_EEPROM, srcs)
                for helper in FLASH_HELPER:
                    self.assertNotIn(helper, srcs)

    def test_the_eeprom_rows_link_the_flash_eeprom_and_its_helper(self):
        for row in ((), ("PERIPH=1",), ("I2C=0",), ("ETH=1",),
                    ("ETH=1", "ETH_CHIP=w5100")):
            with self.subTest(row=row):
                srcs = self.srcs(*row)
                self.assertIn(SOC_EEPROM, srcs)
                self.assertNotIn(CORE_EEPROM, srcs)
                for helper in FLASH_HELPER:
                    self.assertIn(helper, srcs)

    def test_the_default_row_links_every_peripheral(self):
        srcs = self.srcs()
        for src in DEFAULT_PERIPHS:
            self.assertIn(src, srcs)


I2C_SRCS = ("src/hal/cortex-m/rp2350/hal_bus.c", "src/caps/bus.c")
# The converter stays in the PERIPH=0 rows: hal_adc.c builds a stub when
# TFW_FEATURE_ANALOG is 0, so only these four drop out.
PERIPH_ONLY_SRCS = ("src/hal/cortex-m/rp2350/hal_pwm.c", "src/caps/pwm.c",
                    "src/hal/cortex-m/rp2350/hal_tone.c", "src/caps/tone.c")


class Rp2350RowSwitches(unittest.TestCase):

    def srcs(self, *row):
        return var("FW_SRCS", *row)[0].split()

    def test_each_row_defines_only_its_own_switches(self):
        for row, defs in (((), ["-DTFW_CM_I2C=1", "-DTFW_CM_PERIPH=1"]),
                          (("I2C=0",), ["-DTFW_CM_PERIPH=1"]),
                          (("PERIPH=0",), ["-DTFW_CM_I2C=1"]),
                          (("I2C=0", "PERIPH=0"), []),
                          (("ETH=1",), ["-DTFW_CM_I2C=1", "-DTFW_CM_PERIPH=1",
                                        "-DTFW_CM_SPI=1"]),
                          (("ETH=1", "ETH_CHIP=w5100"),
                           ["-DTFW_CM_I2C=1", "-DTFW_CM_PERIPH=1", "-DTFW_CM_SPI=1"])):
            with self.subTest(row=row):
                self.assertEqual(var("BOARD_DEFS", *row)[0].split(), defs)

    def test_the_i2c_off_rows_link_bus_none_and_no_bus_driver(self):
        for row in (("I2C=0",), ("I2C=0", "PERIPH=0")):
            with self.subTest(row=row):
                srcs = self.srcs(*row)
                self.assertIn("src/caps/bus_none.c", srcs)
                for src in I2C_SRCS:
                    self.assertNotIn(src, srcs)

    def test_the_periph_off_rows_link_no_pwm_or_tone(self):
        for row in (("PERIPH=0",), ("I2C=0", "PERIPH=0")):
            with self.subTest(row=row):
                srcs = self.srcs(*row)
                for src in PERIPH_ONLY_SRCS:
                    self.assertNotIn(src, srcs)


SPI_DRIVER = "src/hal/cortex-m/rp2350/pl022.c"


class Rp2350EthernetRows(unittest.TestCase):

    def test_the_ethernet_rows_link_the_w5x00_link_and_the_pl022(self):
        for row, chip, other in ((("ETH=1",), "w5500", "w5100"),
                                 (("ETH=1", "ETH_CHIP=w5100"), "w5100", "w5500")):
            with self.subTest(row=row):
                self.assertIn("soft:" + ",".join(row), var("BOARD_ROWS")[0].split())
                srcs = var("FW_SRCS", *row)[0].split()
                for src in ("src/proto/link_eth.c", "src/net/w5x00.c",
                            f"src/net/{chip}.c", "src/caps/bus.c",
                            "src/hal/cortex-m/rp2350/hal_bus.c", SPI_DRIVER):
                    self.assertEqual(srcs.count(src), 1, src)
                self.assertNotIn(f"src/net/{other}.c", srcs)

    def test_the_serial_rows_link_no_spi_driver(self):
        self.assertTrue(os.path.isfile(os.path.join(REPO, SPI_DRIVER)))
        for row in ((), ("I2C=0",), ("PERIPH=0",), ("I2C=0", "PERIPH=0"),
                    ("PROVISION=1",)):
            with self.subTest(row=row):
                srcs = var("FW_SRCS", *row)[0].split()
                self.assertIn("src/hal/cortex-m/rp2350/hal_soc.c", srcs)
                self.assertNotIn(SPI_DRIVER, srcs)
                self.assertNotIn("src/net/w5x00.c", srcs)
                self.assertNotIn("-DTFW_CM_SPI=1", var("BOARD_DEFS", *row)[0].split())


OTP_WRITE = ("boot/hal/cortex-m/rp2350/rp_otp_prov.c",
             "boot/hal/cortex-m/rp2350/rp_trng.c",
             "src/hal/cortex-m/rp2350/prov_uds.c")


class Rp2350OtpWrite(unittest.TestCase):

    def test_no_row_links_the_otp_write(self):
        for path in OTP_WRITE:  # a renamed file would pass unseen
            self.assertTrue(os.path.isfile(os.path.join(REPO, path)), path)
        names = [os.path.basename(p) for p in OTP_WRITE]
        for row in ((), ("I2C=0",), ("PERIPH=0",), ("I2C=0", "PERIPH=0"),
                    ("PROVISION=1",), ("ETH=1",), ("ETH=1", "ETH_CHIP=w5100")):
            for srcs, beside in (("FW_SRCS", "src/hal/cortex-m/rp2350/hal_soc.c"),
                                 ("BOOT_SRCS", "boot/hal/cortex-m/rp2350/boot_flash.c")):
                with self.subTest(row=row, srcs=srcs):
                    linked = var(srcs, *row)[0].split()
                    self.assertIn(beside, linked)
                    self.assertEqual(
                        [s for s in linked if os.path.basename(s) in names], [])


def flash(fw_dir, *row, picotool=True):
    """`make flash` on a row, FW_DIR=fw_dir, with the stand-in image there
    taken as built (-o): only the ELF size-check reads is compiled, and the
    stand-in is Intel HEX inside the slot, which size-check holds it to
    (stand_in below). Stand-ins first on PATH, picotool and the
    toolchain's objcopy, log any call and fail; with picotool=False there is no
    picotool stand-in, and PATH is one directory of links to every other tool
    on the host's PATH, so no picotool is found and make, sh and the rest are. Either way the result does not
    depend on whether the host has the real one, and with no record in an
    empty record directory nothing could reach a board. Returns the exit
    code, stderr and the stand-in's call log."""
    with tempfile.TemporaryDirectory() as tmp:
        tools = os.path.join(tmp, "bin")
        records = os.path.join(tmp, "records")
        calls = os.path.join(tmp, "picotool.calls")
        os.makedirs(tools)
        os.makedirs(records)
        # The objcopy only satisfies the Makefile's toolchain check: every
        # run stops before the recipe would call it.
        for name in ("picotool", "arm-none-eabi-objcopy")[0 if picotool else 1:]:
            tool = os.path.join(tools, name)
            with open(tool, "w", encoding="utf-8") as f:
                f.write(f'#!/bin/sh\necho {name} "$@" >> "{calls}"\nexit 1\n')
            os.chmod(tool, 0o755)
        # Every other executable the host's PATH finds, linked beside the
        # stand-ins, the first of each name as a lookup would find it: a
        # directory that also holds make or sh is not dropped with picotool.
        for d in os.environ.get("PATH", "").split(os.pathsep):
            if not os.path.isdir(d):
                continue
            for name in os.listdir(d):
                src = os.path.join(d, name)
                dst = os.path.join(tools, name)
                if (name == "picotool" or os.path.lexists(dst) or os.path.isdir(src)
                        or not os.access(src, os.X_OK)):
                    continue
                os.symlink(src, dst)
        env = dict(os.environ, PATH=tools)
        p = subprocess.run(
            ["make", "-s", "--no-print-directory", "-o", fw_dir + "/trusted-firmware.hex",
             "flash", *BOARD, *row, "FW_DIR=" + fw_dir, "CM_PROBE_SERIAL=modelprobe", "CM_RECORD_DIR=" + records],
            cwd=REPO, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
            check=False)
        log = ""
        if os.path.exists(calls):
            with open(calls, encoding="utf-8") as f:
                log = f.read()
    return p.returncode, p.stderr, log


def stand_in(fw_dir, *row):
    """1 KiB of Intel HEX at the start of the row's application slot, as the
    row's trusted-firmware.hex in fw_dir."""
    # The Cortex-M flash tests' writer, loaded by path: one HEX writer for both.
    spec = importlib.util.spec_from_file_location(
        "cortex_m_flash_stand_in", os.path.join(REPO, "scripts", "test_cortex_m_flash.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    base = int(var("FWHASH_BASE", *row)[0], 0)
    with open(os.path.join(fw_dir, "trusted-firmware.hex"), "w", encoding="ascii") as f:
        f.write(mod.intel_hex(base, bytes(range(256)) * 4))


class Rp2350FlashRows(unittest.TestCase):

    def test_every_row_reaches_the_write_path(self):
        for row in ((), ("I2C=1",), ("PERIPH=1",), ("I2C=0",), ("PERIPH=0",),
                    ("ETH=1",), ("ETH=1", "ETH_CHIP=w5100")):
            with tempfile.TemporaryDirectory() as fw_dir:
                stand_in(fw_dir, *row)
                self.write_path(fw_dir, row)

    def write_path(self, fw_dir, row):
        with self.subTest(row=row, picotool=True):
            rc, err, calls = flash(fw_dir, *row)
            self.assertNotEqual(rc, 0)
            self.assertIn("flash: REFUSED. No whole factory record of rp2350-pico2w", err)
            self.assertNotIn("host-test only", err)
            self.assertNotIn("AVR gate", err)
            self.assertEqual(calls, "")  # the guard stops before any picotool call
        with self.subTest(row=row, picotool=False):
            rc, err, calls = flash(fw_dir, *row, picotool=False)
            self.assertNotEqual(rc, 0)
            self.assertIn("flash: picotool is not on PATH", err)
            self.assertNotIn("host-test only", err)
            self.assertNotIn("AVR gate", err)
            self.assertEqual(calls, "")


if __name__ == "__main__":
    unittest.main()
