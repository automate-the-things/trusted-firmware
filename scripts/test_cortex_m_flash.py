# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""The Cortex-M board writes of mk/arch/cortex-m.mk (make scripts-test).

`make -n` shows each silicon board's command lines, checked here by literal:
the tool, its target, the addresses, the record guard. The refusals and the
record-then-write-then-restore order are run for real against
scripts/fake_probe_tool.py on PATH, which talks to no device. No board, no
probe, no network.
"""

import json
import os
import re
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
FAKE = os.path.join(HERE, "fake_probe_tool.py")
TOOLS = ["STM32_Programmer_CLI", "picotool", "JLinkExe", "pyocd", "arm-none-eabi-objcopy"]
BOOT_ROW = "soft-soft-p256-soft-ota0-store0"

# Per board: its tool, the flash base, the slot, the flash size, and the
# literal command lines `make -n` must show for a record read, an image write
# at the slot and the read back of it, with CM_PROBE_SERIAL=SN1.
BOARDS = {
    "stm32h573i-dk": {
        "tool": "STM32_Programmer_CLI",
        "base": "0x08000000", "app": "0x08008000", "total": 2097152,
        "record": "STM32_Programmer_CLI -c port=SWD sn=SN1  -u 0x08000000 2097152 $rec.flash.bin",
        "extra": "STM32_Programmer_CLI -c port=SWD sn=SN1  -ob displ > $rec.optionbytes.txt",
        "write": "STM32_Programmer_CLI -c port=SWD sn=SN1  -d {bin} 0x08008000 -v",
        "readback": "STM32_Programmer_CLI -c port=SWD sn=SN1  -u 0x08008000 $n {bin}.readback",
    },
    "nucleo-h563zi": {
        "tool": "STM32_Programmer_CLI",
        "base": "0x08000000", "app": "0x08008000", "total": 2097152,
        "record": "STM32_Programmer_CLI -c port=SWD sn=SN1  -u 0x08000000 2097152 $rec.flash.bin",
        "extra": "STM32_Programmer_CLI -c port=SWD sn=SN1  -ob displ > $rec.optionbytes.txt",
        "write": "STM32_Programmer_CLI -c port=SWD sn=SN1  -d {bin} 0x08008000 -v",
        "readback": "STM32_Programmer_CLI -c port=SWD sn=SN1  -u 0x08008000 $n {bin}.readback",
    },
    "rp2350-pico2w": {
        "tool": "picotool",
        "base": "0x10000000", "app": "0x10008000", "total": 4194304,
        "record": "picotool save -r 0x10000000 $(printf '0x%x' $(( 0x10000000 + 4194304 ))) $rec.flash.bin -t bin --ser SN1 ",
        "extra": "picotool otp dump --ser SN1  > $rec.otp.txt",
        "write": "picotool load -v {bin} -t bin -o 0x10008000 --ser SN1 ",
        "readback": "picotool save -r 0x10008000 $(printf '0x%x' $(( 0x10008000 + $n ))) {bin}.readback -t bin --ser SN1 ",
    },
    "nrf54l15-dk": {
        "tool": "JLinkExe",
        "base": "0x00000000", "app": "0x00008000", "total": 1560576,
        "record": "printf 'savebin %s,%s,0x%x\\nexit\\n' $rec.flash.bin 0x00000000 1560576 > $rec.flash.bin.jlink && "
                  "JLinkExe -USB SN1 -device NRF54L15_M33 -if SWD -speed 4000 -autoconnect 1 -ExitOnError 1 -NoGui 1  "
                  "-CommandFile $rec.flash.bin.jlink",
        "extra": "printf 'savebin %s,%s,0x%x\\nexit\\n' $rec.uicr.bin 0x00FFD000 4096 > $rec.uicr.bin.jlink",
        "write": "printf 'loadbin %s,%s\\nverifybin %s,%s\\nexit\\n' {bin} 0x00008000 {bin} 0x00008000 > {bin}.jlink",
        "readback": "printf 'savebin %s,%s,0x%x\\nexit\\n' {bin}.readback 0x00008000 $n > {bin}.readback.jlink",
    },
    "frdm-mcxn947": {
        "tool": "pyocd",
        "base": "0x10000000", "app": "0x10008000", "total": 2097152,
        "record": "pyocd cmd -t mcxn947vdf -u SN1  -c \"halt\" -c \"savemem 0x10000000 2097152 $rec.flash.bin\"",
        "extra": "echo 'no protected-flash read: its place in the MCXN947 map is not cited yet' > $rec.extra.txt",
        "write": "pyocd load -t mcxn947vdf -u SN1  --format bin --base-address 0x10008000 {bin}",
        "readback": "pyocd cmd -t mcxn947vdf -u SN1  -c \"halt\" -c \"savemem 0x10008000 $n {bin}.readback\"",
    },
}


# A board whose default image turns features on builds it under a longer
# directory (mk/firmware.mk's FW_DIR): the Pico 2 W's carries I2C and PERIPH.
DEFAULT_ROW = {"rp2350-pico2w": "soft-i2c-analog-pwm-tone-eeprom"}


# Each board's CM_FLASH_TOOL, and the record command a refused write gives: with the
# tool and the directory of the run that refused, or the record it takes is not
# the one the next run reads (#608).
FLASH_TOOL = {"stm32h573i-dk": "stm32cubeprog", "nucleo-h563zi": "stm32cubeprog", "rp2350-pico2w": "picotool",
              "nrf54l15-dk": "jlink", "frdm-mcxn947": "pyocd"}
RECORD_HINT = "make board-record BOARD={board} CM_FLASH_TOOL={tool} CM_PROBE_SERIAL=SN1 CM_RECORD_DIR={records}"

# The boards cortex-m-dk-image signs a set for, and those bench-flash writes one to.
DK_BOARDS = ("stm32h573i-dk", "nucleo-h563zi", "frdm-mcxn947", "rp2350-pico2w")
BENCH_BOARDS = ("stm32h573i-dk", "nucleo-h563zi", "frdm-mcxn947", "rp2350-pico2w")


PRINT = "tfw-print-%: ; @echo $($*)"


def slot(board):
    """The board's application slot as (base, size): [FWHASH_BASE, FWHASH_BASE
    + FW_SLOT_SIZE), the region size-check and flash hold the HEX to
    (mk/firmware.mk): FWHASH_SIZE less the boot trailer on a board with a
    tfw-boot row."""
    p = subprocess.run(["make", "-s", "--no-print-directory", "--eval", PRINT, "tfw-print-FWHASH_BASE",
                        "tfw-print-FW_SLOT_SIZE", f"BOARD={board}"],
                       cwd=REPO, capture_output=True, text=True, check=False)
    if p.returncode != 0:
        raise AssertionError(f"make print FWHASH_BASE FW_SLOT_SIZE: {p.stderr}")
    base, size = p.stdout.split()
    return int(base, 0), int(size, 0)


def intel_hex(base, data):
    """data at address base as Intel HEX, as objcopy writes it: an extended
    linear address record wherever the upper 16 bits change, data records of
    at most 16 bytes that never cross a 64 KiB boundary, the end-of-file
    record."""
    lines, upper, off = [], None, 0

    def record(addr, rtype, payload):
        r = bytes([len(payload), addr >> 8 & 0xFF, addr & 0xFF, rtype]) + payload
        lines.append(":" + (r + bytes([-sum(r) & 0xFF])).hex().upper())

    while off < len(data):
        addr = base + off
        if addr >> 16 != upper:
            upper = addr >> 16
            record(0, 0x04, upper.to_bytes(2, "big"))
        n = min(16, len(data) - off, 0x10000 - (addr & 0xFFFF))
        record(addr & 0xFFFF, 0x00, data[off:off + n])
        off += n
    record(0, 0x01, b"")
    return "\n".join(lines) + "\n"


def hex_of(board, boot=False):
    if boot:
        return f"build/{board}/boot/{BOOT_ROW}/tfw-boot.hex"
    return f"build/{board}/{DEFAULT_ROW.get(board, 'soft')}/trusted-firmware.hex"


class Bench(unittest.TestCase):
    """A temporary directory with the fake tools on PATH and a record dir."""

    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="cmflash-")
        self.bin = os.path.join(self.tmp, "bin")
        os.mkdir(self.bin)
        for tool in TOOLS:
            os.symlink(FAKE, os.path.join(self.bin, tool))
        self.records = os.path.join(self.tmp, "records")
        self.log = os.path.join(self.tmp, "calls.log")
        self.env = dict(os.environ, PATH=self.bin + os.pathsep + os.environ["PATH"],
                        FAKE_LOG=self.log, FAKE_MEM=os.path.join(self.tmp, "mem.json"))

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def make(self, *args, dry=False, path=None):
        env = dict(self.env)
        if path is not None:
            env["PATH"] = path
        cmd = ["make", "--no-print-directory", "-s"] + (["-n"] if dry else []) + list(args)
        return subprocess.run(cmd, cwd=REPO, env=env, capture_output=True, text=True, check=False)

    def calls(self):
        if not os.path.exists(self.log):
            return []
        with open(self.log, encoding="utf-8") as f:
            return f.read().splitlines()

    def image(self, board, content=None):
        """A stand-in .hex under the temporary directory; FW_DIR points there.
        By default 1 KiB of Intel HEX at the start of the board's application
        slot: flash depends on size-check, which reads the HEX over the slot
        and refuses anything else, so only a stand-in
        it accepts reaches the flash recipe's own refusals. content (bytes)
        replaces it, for the tests of that check."""
        fw = os.path.join(self.tmp, "fw-" + board)
        os.makedirs(fw, exist_ok=True)
        hexfile = os.path.join(fw, "trusted-firmware.hex")
        if content is None:
            content = intel_hex(slot(board)[0], bytes(range(256)) * 4).encode("ascii")
        with open(hexfile, "wb") as f:
            f.write(content)
        return fw, hexfile

    def flash(self, board, *extra, content=None):
        fw, hexfile = self.image(board, content)
        return self.make("flash", f"BOARD={board}", f"FW_DIR={fw}", "-o", hexfile,
                         f"CM_RECORD_DIR={self.records}", *extra)


class TestDryRun(Bench):
    def test_flash_lines(self):
        # flash checks the HEX itself, into a directory of its own
        # (mktemp -d), and programs the image that check wrote there,
        # never the HEX read again nor a file named for a process id.
        for board, b in BOARDS.items():
            with self.subTest(board=board):
                r = self.make("flash", f"BOARD={board}", "CM_PROBE_SERIAL=SN1", "-o", hex_of(board), dry=True)
                self.assertEqual(r.returncode, 0, r.stderr)
                out = r.stdout
                binfile = '"$d/image.bin"'
                self.assertIn(f'd=$(mktemp -d "{hex_of(board)[:-4]}.flash.XXXXXX")', out)
                self.assertIn("trap 'rm -rf \"$d\"' EXIT", out)
                self.assertIn(f"python3 -B scripts/fwhash.py --base {b['app']} --size {slot(board)[1]} "
                              f'--write-image "$d/image.bin" {hex_of(board)}', out)
                self.assertNotIn("held-", out)
                # The check comes before the record guard, the write after both.
                self.assertLess(out.index("--write-image"), out.index("REFUSED. No whole factory record"))
                self.assertIn(f"command -v {b['tool']} >/dev/null", out)
                self.assertIn(f"for f in build/records/{board}-SN1-*.flash.bin; do", out)
                self.assertIn(f"[ \"$(stat -c %s \"$f\")\" -eq {b['total']} ] && sha256sum -c --status \"$f.sha256\"", out)
                self.assertIn(RECORD_HINT.format(board=board, tool=FLASH_TOOL[board], records="build/records"), out)
                self.assertNotIn("objcopy", out)
                self.assertNotIn("mktemp --suffix=.bin", out)
                self.assertIn(b["write"].format(bin=binfile), out)
                self.assertIn(b["readback"].format(bin=binfile), out)
                self.assertIn(f"cmp {binfile} {binfile}.readback", out)
                # The guard comes before the write.
                self.assertLess(out.index("REFUSED. No whole factory record"), out.index(b["write"].format(bin=binfile)))

    def test_boot_flash_lines(self):
        for board, b in BOARDS.items():
            with self.subTest(board=board):
                r = self.make("boot-flash", f"BOARD={board}", "CM_PROBE_SERIAL=SN1", "-o", hex_of(board, True), dry=True)
                self.assertEqual(r.returncode, 0, r.stderr)
                binfile = '"$img"'
                self.assertIn(f'img=$(mktemp --suffix=.bin "{hex_of(board, True)[:-4]}.flash.XXXXXX")', r.stdout)
                write = b["write"].format(bin=binfile).replace(b["app"], b["base"])
                self.assertIn(write, r.stdout)
                self.assertIn(f"for f in build/records/{board}-SN1-*.flash.bin; do", r.stdout)

    def test_boot_flash_names_the_signed_set(self):
        # The plain build has no pinned key and boot-flash writes no platform
        # block, so the board halts silently after a write that read back equal
        # (#608): the last line says so and names the set that boots, and
        # bench-flash only on a board it writes.
        for board, b in BOARDS.items():
            with self.subTest(board=board):
                r = self.make("boot-flash", f"BOARD={board}", "CM_PROBE_SERIAL=SN1", "-o", hex_of(board, True), dry=True)
                self.assertEqual(r.returncode, 0, r.stderr)
                named = f"make cortex-m-dk-image BOARD={board}"
                if board not in DK_BOARDS:
                    self.assertNotIn("cortex-m-dk-image", r.stdout)
                    continue
                self.assertIn("it halts silently", r.stdout)
                self.assertIn(named, r.stdout)
                self.assertLess(r.stdout.index("read back equal"), r.stdout.index(named))
                (self.assertIn if board in BENCH_BOARDS else self.assertNotIn)(
                    f"make bench-flash BOARD={board}", r.stdout)

    def test_record_lines(self):
        for board, b in BOARDS.items():
            with self.subTest(board=board):
                r = self.make("board-record", f"BOARD={board}", "CM_PROBE_SERIAL=SN1", dry=True)
                self.assertEqual(r.returncode, 0, r.stderr)
                out = r.stdout
                self.assertIn(f"rec=build/records/{board}-SN1-$(date -u +%Y%m%dT%H%M%SZ);", out)
                self.assertIn(b["record"], out)
                self.assertIn(b["extra"], out)
                self.assertIn(f"if [ \"$n\" -ne {b['total']} ]; then", out)
                self.assertIn("sha256sum $rec.flash.bin > $rec.flash.bin.sha256", out)

    def test_restore_lines(self):
        for board, b in BOARDS.items():
            with self.subTest(board=board):
                img = f"{self.tmp}/{board}-SN1-20261021T000000Z.flash.bin"
                open(img, "wb").close()
                r = self.make("board-restore", f"BOARD={board}", "CM_PROBE_SERIAL=SN1",
                              f"BOARD_RESTORE_IMAGE={img}", dry=True)
                self.assertEqual(r.returncode, 0, r.stderr)
                self.assertIn(f"case \"$(basename {img})\" in {board}-SN1-*.flash.bin) ;;", r.stdout)
                write = b["write"].format(bin=img).replace(b["app"], b["base"])
                self.assertIn(write, r.stdout)

    def test_restore_needs_a_record(self):
        r = self.make("board-restore", "BOARD=stm32h573i-dk", "CM_PROBE_SERIAL=SN1", dry=True)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("board-restore: set BOARD_RESTORE_IMAGE", r.stderr)

    def test_no_refused_operation_in_any_line(self):
        for board in BOARDS:
            for goal, extra in (("flash", ["-o", hex_of(board)]), ("board-record", [])):
                r = self.make(goal, f"BOARD={board}", "CM_PROBE_SERIAL=SN1", *extra, dry=True)
                for line in r.stdout.split(";"):
                    if "echo" in line or "case" in line or "*erase*" in line:
                        continue
                    for word in ("erase", "-e all", "unlock", "recover", "RDP=", "otp set", "otp load", "fuse", "-lock"):
                        self.assertNotIn(word, line, f"{board} {goal}: {line}")


class TestBenchFlash(Bench):
    """bench-flash writes a packed bench set (#426): the boot, the application
    and the platform block, each part on its own at its region's base and read
    back on its own, and no byte between them, so the user EEPROM is left as it
    was."""

    # Per board: the boot region, the slot (FWHASH_SIZE), the platform block
    # and the user EEPROM, as board_profile.h has them without TF-M.
    MAP = {
        "stm32h573i-dk": {"boot": (0x08000000, 32768), "app": (0x08008000, 131072),
                          "platform": (0x080FE000, 0x2000), "ee": (0x081FE000, 0x2000)},
        "nucleo-h563zi": {"boot": (0x08000000, 32768), "app": (0x08008000, 131072),
                          "platform": (0x080FE000, 0x2000), "ee": (0x081FE000, 0x2000)},
        "frdm-mcxn947": {"boot": (0x10000000, 32768), "app": (0x10008000, 131072),
                         "platform": (0x101FE000, 0x2000), "ee": (0x101FC000, 0x2000)},
        "rp2350-pico2w": {"boot": (0x10000000, 32768), "app": (0x10008000, 131072),
                          "platform": (0x103FF000, 0x1000), "ee": (0x103FE000, 0x1000)},
    }
    DATA = {"boot": b"B" * 64, "app": b"A" * 80, "platform": b"P" * 48}

    def bench_set(self, board, names=("boot", "app", "platform"), extra=()):
        """A packed set of the parts names at their regions' bases, with the
        (address, bytes) records of extra after them."""
        parts = [(self.MAP[board][n][0], self.DATA[n]) for n in names] + list(extra)
        eof = ":00000001FF\n"
        path = os.path.join(self.tmp, "bench.hex")
        with open(path, "w", encoding="ascii") as f:
            f.write("".join(intel_hex(at, data).replace(eof, "") for at, data in parts) + eof)
        return path

    def goal(self, goal, board, *extra):
        return self.make(goal, f"BOARD={board}", "CM_PROBE_SERIAL=SN1",
                         f"CM_RECORD_DIR={self.records}", *extra)

    def mem(self):
        with open(self.env["FAKE_MEM"], encoding="utf-8") as f:
            return {int(k): bytes.fromhex(v) for k, v in json.load(f).items()}

    def seed_eeprom(self, board):
        """A user EEPROM value in the fake flash, as the application left it."""
        mem = {}
        if os.path.exists(self.env["FAKE_MEM"]):
            with open(self.env["FAKE_MEM"], encoding="utf-8") as f:
                mem = json.load(f)
        mem[str(self.MAP[board]["ee"][0])] = (b"user-value" * 4).hex()
        with open(self.env["FAKE_MEM"], "w", encoding="utf-8") as f:
            json.dump(mem, f)

    def refused(self, board, path, why, *extra):
        self.assertEqual(self.goal("board-record", board).returncode, 0)
        before = self.calls()
        r = self.goal("bench-flash", board, f"BENCH_FLASH_HEX={path}", *extra)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn(why, r.stderr)
        self.assertIn(f"bench-flash: {path} is not a whole bench set of {board}: nothing written", r.stderr)
        self.assertEqual(self.calls(), before)

    def test_each_part_is_written_on_its_own_after_a_record(self):
        for board, regions in self.MAP.items():
            with self.subTest(board=board):
                path = self.bench_set(board)
                self.assertEqual(self.goal("board-record", board).returncode, 0)
                r = self.goal("bench-flash", board, f"BENCH_FLASH_HEX={path}")
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertEqual(self.mem(), {regions[n][0]: d for n, d in self.DATA.items()})
                self.assertEqual([], [n for n in os.listdir(self.tmp) if ".flash." in n])
                os.remove(self.env["FAKE_MEM"])

    def test_the_user_eeprom_is_left_as_it_was(self):
        for board, regions in self.MAP.items():
            with self.subTest(board=board):
                path = self.bench_set(board)
                self.assertEqual(self.goal("board-record", board).returncode, 0)
                self.seed_eeprom(board)
                r = self.goal("bench-flash", board, f"BENCH_FLASH_HEX={path}")
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertEqual(self.mem().get(regions["ee"][0]), b"user-value" * 4)
                os.remove(self.env["FAKE_MEM"])

    def test_the_addresses_are_the_profiles(self):
        for board, regions in self.MAP.items():
            with self.subTest(board=board):
                r = self.goal("bench-flash", board, f"BENCH_FLASH_HEX={self.bench_set(board)}", "-n")
                self.assertEqual(r.returncode, 0, r.stderr)
                for name in ("boot", "app", "platform"):
                    base, size = regions[name]
                    self.assertIn(f"--part {name}:0x{base:08X}:{size}:", r.stdout)
                base, size = regions["ee"]
                self.assertIn(f"--keep-out 0x{base:08X}:{size} --sector {regions['platform'][1]} ", r.stdout)

    def test_the_platform_block_is_one_flash_sector(self):
        # bench-flash takes TFW_CM_PLATFORM_SIZE as the erase unit: it must be
        # the flash driver's sector.
        drivers = {"stm32h573i-dk": ("src/hal/cortex-m/stm32h5/soc_regs.h", "TFW_H5_FLASH_SECTOR"),
                   "nucleo-h563zi": ("src/hal/cortex-m/stm32h5/soc_regs.h", "TFW_H5_FLASH_SECTOR"),
                   "frdm-mcxn947": ("boot/hal/cortex-m/mcxn94x/mcxn_flash.h", "TFW_MCXN_FLASH_SECTOR"),
                   "rp2350-pico2w": ("boot/hal/cortex-m/rp2350/rp_flash.h", "TFW_RP_FLASH_SECTOR")}
        for board, (header, name) in drivers.items():
            with self.subTest(board=board):
                with open(os.path.join(REPO, header), encoding="utf-8") as f:
                    m = re.search(rf"#define {name}\s+(0x[0-9A-Fa-f]+|\d+)u", f.read())
                self.assertIsNotNone(m, header)
                self.assertEqual(int(m.group(1), 0), self.MAP[board]["platform"][1])

    def test_an_application_only_hex_is_refused(self):
        board = "frdm-mcxn947"
        self.refused(board, self.bench_set(board, ("app",)), "no boot part at 0x10000000")

    def test_a_set_without_its_platform_block_is_refused(self):
        board = "stm32h573i-dk"
        self.refused(board, self.bench_set(board, ("boot", "app")), "no platform part at 0x080FE000")

    def test_a_record_in_the_user_eeprom_is_refused(self):
        board = "frdm-mcxn947"
        path = self.bench_set(board, extra=[(0x101FC000, b"E" * 16)])
        self.refused(board, path, "a record names the byte at 0x101FC000, outside the set's regions")

    def test_a_part_off_its_base_is_refused(self):
        board = "frdm-mcxn947"
        path = self.bench_set(board, ("boot", "app"), extra=[(0x101FE010, b"P" * 16)])
        self.refused(board, path, "the platform part starts at 0x101FE010, not at its region's base 0x101FE000")

    def test_a_set_past_the_flash_is_refused(self):
        board = "frdm-mcxn947"
        path = self.bench_set(board, extra=[(0x10200000, b"X")])
        self.refused(board, path, "a record names the byte at 0x10200000, outside the set's regions")

    def test_a_part_that_reads_back_altered_fails(self):
        for name in ("boot", "app", "platform"):
            with self.subTest(part=name):
                board = "frdm-mcxn947"
                at = self.MAP[board][name][0]
                path = self.bench_set(board)
                self.assertEqual(self.goal("board-record", board).returncode, 0)
                self.env["FAKE_CORRUPT"] = hex(at)
                try:
                    r = self.goal("bench-flash", board, f"BENCH_FLASH_HEX={path}")
                finally:
                    del self.env["FAKE_CORRUPT"]
                self.assertNotEqual(r.returncode, 0)
                self.assertIn(f"READ-BACK MISMATCH at 0x{at:08X}", r.stderr)
                self.assertNotIn("read back equal", r.stdout)

    def test_boot_flash_refuses_the_set(self):
        board = "frdm-mcxn947"
        path = self.bench_set(board)
        self.assertEqual(self.goal("board-record", board).returncode, 0)
        before = self.calls()
        r = self.goal("boot-flash", board, f"BOOT_FLASH_HEX={path}")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("does not fit [0x10000000, 0x10000000 + 32768) of frdm-mcxn947: nothing written", r.stderr)
        self.assertEqual(self.calls(), before)

    def test_a_set_without_a_record_is_refused(self):
        path = self.bench_set("frdm-mcxn947")
        r = self.goal("bench-flash", "frdm-mcxn947", f"BENCH_FLASH_HEX={path}")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("bench-flash: REFUSED. No whole factory record of frdm-mcxn947 with probe SN1", r.stderr)
        self.assertEqual(self.calls(), [])

    def test_bench_flash_writes_the_pico_set_at_the_flash_base(self):
        # picotool over USB: each part a `load -v` at its own address, the boot
        # at the flash base, and a `save` of the same range before the next.
        board = "rp2350-pico2w"
        path = self.bench_set(board)
        self.assertEqual(self.goal("board-record", board).returncode, 0)
        before = len(self.calls())
        r = self.goal("bench-flash", board, f"BENCH_FLASH_HEX={path}")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        calls = [re.sub(r"\S*/(\w+\.bin)", r"\1", c) for c in self.calls()[before:]]
        self.assertEqual(calls, [
            "picotool load -v boot.bin -t bin -o 0x10000000 --ser SN1",
            "picotool save -r 0x10000000 0x10000040 boot.bin.readback -t bin --ser SN1",
            "picotool load -v app.bin -t bin -o 0x10008000 --ser SN1",
            "picotool save -r 0x10008000 0x10008050 app.bin.readback -t bin --ser SN1",
            "picotool load -v platform.bin -t bin -o 0x103FF000 --ser SN1",
            "picotool save -r 0x103FF000 0x103ff030 platform.bin.readback -t bin --ser SN1"])
        self.assertIn("each read back equal", r.stdout)

    def test_bench_flash_on_the_pico_without_a_record_is_refused(self):
        board = "rp2350-pico2w"
        r = self.goal("bench-flash", board, f"BENCH_FLASH_HEX={self.bench_set(board)}")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn(f"bench-flash: REFUSED. No whole factory record of {board} with probe SN1 in {self.records}/", r.stderr)
        self.assertIn(RECORD_HINT.format(board=board, tool="picotool", records=self.records), r.stderr)
        self.assertEqual(self.calls(), [])

    def test_bench_flash_writes_the_nucleo_set_after_a_record(self):
        # Without the record of the factory state nothing reaches the probe.
        # With it, STM32CubeProgrammer writes and reads back each part at its
        # own address, and is asked for no option byte and no erase.
        board = "nucleo-h563zi"
        path = self.bench_set(board)
        r = self.goal("bench-flash", board, f"BENCH_FLASH_HEX={path}")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn(f"bench-flash: REFUSED. No whole factory record of {board} with probe SN1 in {self.records}/", r.stderr)
        self.assertIn(RECORD_HINT.format(board=board, tool="stm32cubeprog", records=self.records), r.stderr)
        self.assertEqual(self.calls(), [])

        self.assertEqual(self.goal("board-record", board).returncode, 0)
        before = len(self.calls())
        r = self.goal("bench-flash", board, f"BENCH_FLASH_HEX={path}")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        calls = [re.sub(r"\S*/(\w+\.bin)", r"\1", c) for c in self.calls()[before:]]
        cli = "STM32_Programmer_CLI -c port=SWD sn=SN1"
        self.assertEqual(calls, [
            f"{cli} -d boot.bin 0x08000000 -v",
            f"{cli} -u 0x08000000 64 boot.bin.readback",
            f"{cli} -d app.bin 0x08008000 -v",
            f"{cli} -u 0x08008000 80 app.bin.readback",
            f"{cli} -d platform.bin 0x080FE000 -v",
            f"{cli} -u 0x080FE000 48 platform.bin.readback"])
        self.assertIn("each read back equal", r.stdout)

    def test_a_board_without_a_bench_set_is_refused(self):
        path = self.bench_set("frdm-mcxn947")
        for board in ("nrf54l15-dk", "mps2-an505", "atmega2560"):
            with self.subTest(board=board):
                r = self.goal("bench-flash", board, f"BENCH_FLASH_HEX={path}")
                self.assertNotEqual(r.returncode, 0)
                self.assertIn(f"bench-flash: BOARD={board} is not one of {' '.join(BENCH_BOARDS)}", r.stderr)
                self.assertEqual(self.calls(), [])

    def test_a_gated_board_is_refused(self):
        board = "frdm-mcxn947"
        path = self.bench_set(board)
        self.assertEqual(self.goal("board-record", board).returncode, 0)
        before = self.calls()
        r = self.goal("bench-flash", board, f"BENCH_FLASH_HEX={path}", "CM_FLASH_GATED_WHY=is held back")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("bench-flash: REFUSED. frdm-mcxn947 is held back", r.stderr)
        self.assertEqual(self.calls(), before)


class TestQemuBoard(Bench):
    def test_flash_and_record_keep_their_refusal(self):
        r = self.flash("mps2-an505")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("flash: mps2-an505 is an emulated board: QEMU loads the image (make integration-test-cortex-m)", r.stderr)
        r = self.make("board-record", "BOARD=mps2-an505")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("board-record: mps2-an505 is an emulated board: it has no factory state", r.stderr)
        r = self.make("board-restore", "BOARD=mps2-an505")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("board-restore: mps2-an505 is an emulated board: it has no factory state", r.stderr)


class TestRefusals(Bench):
    def test_write_without_record_is_refused(self):
        for board in BOARDS:
            with self.subTest(board=board):
                r = self.flash(board, "CM_PROBE_SERIAL=SN1")
                self.assertNotEqual(r.returncode, 0)
                self.assertIn(f"flash: REFUSED. No whole factory record of {board} with probe SN1", r.stderr)
                hint = RECORD_HINT.format(board=board, tool=FLASH_TOOL[board], records=self.records)
                self.assertIn(f"  {hint}\n", r.stderr)
                self.assertEqual(self.calls(), [])

    def test_the_record_hint_names_the_tool_of_the_run(self):
        # A run with another tool than the board's own: the record it asks for is that tool's.
        r = self.flash("stm32h573i-dk", "CM_PROBE_SERIAL=SN1", "CM_FLASH_TOOL=pyocd")
        self.assertNotEqual(r.returncode, 0)
        hint = RECORD_HINT.format(board="stm32h573i-dk", tool="pyocd", records=self.records)
        self.assertIn(f"  {hint}\n", r.stderr)

    def test_boot_flash_without_record_is_refused(self):
        # A HEX that fits the boot region, so the record alone stops the write.
        for board, b in BOARDS.items():
            with self.subTest(board=board):
                hexfile = os.path.join(self.tmp, "boot.hex")
                with open(hexfile, "w", encoding="ascii") as f:
                    f.write(intel_hex(int(b["base"], 0), b"boot" * 16))
                r = self.make("boot-flash", f"BOARD={board}", f"BOOT_FLASH_HEX={hexfile}", "CM_PROBE_SERIAL=SN1",
                              f"CM_RECORD_DIR={self.records}")
                self.assertNotEqual(r.returncode, 0)
                self.assertIn(f"boot-flash: REFUSED. No whole factory record of {board} with probe SN1", r.stderr)
                self.assertEqual(self.calls(), [])

    def test_write_without_serial_is_refused(self):
        r = self.flash("stm32h573i-dk")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("flash: REFUSED. Name the probe: make flash BOARD=stm32h573i-dk CM_PROBE_SERIAL=<serial>", r.stderr)
        self.assertEqual(self.calls(), [])

    def test_refused_probe_args(self):
        for args in ("-ob RDP=0xBB", "-e all", "--erase=chip", "-lock", "unlock", "otp set"):
            with self.subTest(args=args):
                if os.path.exists(self.log):
                    os.remove(self.log)
                r = self.make("board-record", "BOARD=stm32h573i-dk", "CM_PROBE_SERIAL=SN1",
                              f"CM_RECORD_DIR={self.records}", f"CM_PROBE_ARGS={args}")
                self.assertNotEqual(r.returncode, 0)
                self.assertIn("names an erase, option-byte, protection, lock, OTP or fuse operation", r.stderr)
                self.assertEqual(self.calls(), [])

    def test_missing_tool_names_it(self):
        os.remove(os.path.join(self.bin, "picotool"))
        path = self.bin + os.pathsep + "/usr/bin" + os.pathsep + "/bin"
        r = self.make("board-record", "BOARD=rp2350-pico2w", "CM_PROBE_SERIAL=SN1",
                      f"CM_RECORD_DIR={self.records}", path=path)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("board-record: picotool is not on PATH: rp2350-pico2w is written with it. "
                      "To get it: build and install picotool 2.0.0 or later from https://github.com/raspberrypi/picotool",
                      r.stderr)

    def test_short_read_is_not_a_record(self):
        self.env["FAKE_SHORT"] = "1"
        r = self.make("board-record", "BOARD=stm32h573i-dk", "CM_PROBE_SERIAL=SN1", f"CM_RECORD_DIR={self.records}")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("bytes, not the part's 2097152", r.stderr)
        self.assertTrue(all(n.endswith((".short", ".optionbytes.txt")) for n in os.listdir(self.records)))
        del self.env["FAKE_SHORT"]
        r = self.flash("stm32h573i-dk", "CM_PROBE_SERIAL=SN1")
        self.assertIn("REFUSED. No whole factory record", r.stderr)

    def test_pyocd_record_reads_the_option_bytes(self):
        # OPTSR2_CUR with TZEN 0xB4 and OPTSR_CUR with PRODUCT_STATE 0xED (Open); every other register reads 0xffffffff.
        with open(self.env["FAKE_MEM"], "w", encoding="utf-8") as f:
            json.dump({str(0x40022070): "7c0100b4", str(0x40022050): "f8ed302d"}, f)
        r = self.make("board-record", "BOARD=stm32h573i-dk", "CM_FLASH_TOOL=pyocd", "CM_PROBE_SERIAL=SN1",
                      f"CM_RECORD_DIR={self.records}")
        self.assertEqual(r.returncode, 0, r.stderr)
        (ob,) = [n for n in os.listdir(self.records) if n.endswith(".extra.txt")]
        with open(os.path.join(self.records, ob), encoding="utf-8") as f:
            text = f.read()
        self.assertIn("OPTSR2_CUR : 0xb400017c\n", text)
        self.assertIn("SECWM1R_CUR : 0xffffffff\n", text)
        self.assertIn("TZEN : 0xB4\n", text)
        self.assertIn("PRODUCT_STATE : 0xED\n", text)
        self.assertFalse(any(n.endswith(".raw") for n in os.listdir(self.records)))
        calls = "\n".join(self.calls())
        self.assertIn("read32 0x40022070", calls)
        self.assertNotIn("write", calls)


class TestSlotCheck(Bench):
    """flash depends on size-check, which holds the HEX to the board's
    application slot (mk/firmware.mk). A stand-in the
    check refuses stops flash before any tool runs, so the refusal tests above
    pass only with a stand-in that is Intel HEX inside the slot, and a stand-in
    that is not can never hide a slot failure behind a refusal it expects."""

    def test_the_stand_in_is_intel_hex_inside_each_slot(self):
        for board in [*BOARDS, "mps2-an505"]:
            with self.subTest(board=board):
                _, hexfile = self.image(board)
                base, size = slot(board)
                r = subprocess.run(["python3", "-B", os.path.join(HERE, "fwhash.py"), "--base", str(base),
                                    "--size", str(size), hexfile], capture_output=True, text=True, check=False)
                self.assertEqual(r.returncode, 0, r.stderr)
                self.assertEqual(r.stdout.split()[1], "1024")

    def test_a_hex_outside_the_slot_or_not_hex_stops_flash(self):
        board = "stm32h573i-dk"
        base, size = slot(board)
        for name, content in (
                ("raw bytes", bytes(range(256)) * 4),
                ("past the slot", intel_hex(base + size - 4, bytes(8)).encode("ascii")),
                ("below the slot", intel_hex(base - 4, bytes(8)).encode("ascii")),
                ("no end-of-file record", intel_hex(base, bytes(16)).encode("ascii")[:-12])):
            with self.subTest(stand_in=name):
                r = self.flash(board, "CM_PROBE_SERIAL=SN1", content=content)
                self.assertNotEqual(r.returncode, 0)
                self.assertIn(f"does not fit the application slot of {board}", r.stdout)
                self.assertNotIn("REFUSED", r.stderr)
                self.assertEqual(self.calls(), [])

    def test_flash_writes_the_bytes_the_slot_check_held(self):
        # The bytes programmed are fwhash.py's image of the HEX, as
        # size-check and provenance-one take it: from the slot's base, a gap
        # read as erased flash (0xFF). objcopy -O binary starts at the first
        # record and fills a gap with 0x00, so its copy of this image would
        # go to the slot's base shifted by 16 bytes.
        board = "stm32h573i-dk"
        base, _ = slot(board)
        data = bytes(range(1, 33))
        rec = self.make("board-record", f"BOARD={board}", "CM_PROBE_SERIAL=SN1",
                        f"CM_RECORD_DIR={self.records}")
        self.assertEqual(rec.returncode, 0, rec.stderr)
        content = (intel_hex(base + 16, data[:16]) + intel_hex(base + 48, data[16:])).encode("ascii")
        content = content.replace(b":00000001FF\n", b"", 1)
        r = self.flash(board, "CM_PROBE_SERIAL=SN1", content=content)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        with open(self.env["FAKE_MEM"], encoding="utf-8") as f:
            written = bytes.fromhex(json.load(f)[str(base)])
        self.assertEqual(written, b"\xff" * 16 + data[:16] + b"\xff" * 16 + data[16:])

    def test_flash_writes_an_image_file_of_its_own(self):
        # The raw image is a file of this run's own, so a file
        # another flash of the image directory left at the fixed name (here
        # other bytes) is neither programmed nor replaced, and the run's own
        # image, read-back and command files are gone when it ends.
        board = "stm32h573i-dk"
        base, _ = slot(board)
        rec = self.make("board-record", f"BOARD={board}", "CM_PROBE_SERIAL=SN1",
                        f"CM_RECORD_DIR={self.records}")
        self.assertEqual(rec.returncode, 0, rec.stderr)
        fw, _ = self.image(board)
        other = os.path.join(fw, "trusted-firmware.bin")
        with open(other, "wb") as f:
            f.write(b"another flash's image")
        r = self.flash(board, "CM_PROBE_SERIAL=SN1")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        with open(self.env["FAKE_MEM"], encoding="utf-8") as f:
            written = bytes.fromhex(json.load(f)[str(base)])
        self.assertEqual(written, bytes(range(256)) * 4)
        with open(other, "rb") as f:
            self.assertEqual(f.read(), b"another flash's image")
        self.assertEqual([], [n for n in os.listdir(fw) if ".flash." in n])

    def test_flash_programs_the_image_size_check_held(self):
        # Another build of the image directory replaces the HEX
        # after this make's size-check held it (here a sha256sum on PATH that
        # swaps it when the flash recipe's record guard checks a record, after
        # size-check); flash
        # programs the bytes size-check held, never the other build's, and
        # the held image is gone when the run ends.
        board = "stm32h573i-dk"
        base, _ = slot(board)
        rec = self.make("board-record", f"BOARD={board}", "CM_PROBE_SERIAL=SN1",
                        f"CM_RECORD_DIR={self.records}")
        self.assertEqual(rec.returncode, 0, rec.stderr)
        fw, hexfile = self.image(board)
        other = os.path.join(self.tmp, "other.hex")
        with open(other, "w", encoding="ascii") as f:
            f.write(intel_hex(base, b"another build's image"))
        shim = os.path.join(self.bin, "sha256sum")
        with open(shim, "w", encoding="utf-8") as f:
            f.write(f"#!/bin/sh\n[ \"$1\" != -c ] || cp '{other}' '{hexfile}'\nexec {shutil.which('sha256sum')} \"$@\"\n")
        os.chmod(shim, 0o755)
        r = self.make("flash", f"BOARD={board}", f"FW_DIR={fw}", "-o", hexfile,
                      f"CM_RECORD_DIR={self.records}", "CM_PROBE_SERIAL=SN1")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        with open(hexfile, encoding="ascii") as f:
            self.assertIn(intel_hex(base, b"another build's image"), f.read(), "the HEX was not replaced")
        with open(self.env["FAKE_MEM"], encoding="utf-8") as f:
            written = bytes.fromhex(json.load(f)[str(base)])
        self.assertEqual(written, bytes(range(256)) * 4)
        self.assertEqual([], [n for n in os.listdir(fw) if ".flash." in n])

    def _record(self, board):
        rec = self.make("board-record", f"BOARD={board}", "CM_PROBE_SERIAL=SN1",
                        f"CM_RECORD_DIR={self.records}")
        self.assertEqual(rec.returncode, 0, rec.stderr)

    def _on_record_check(self, script):
        """A sha256sum on PATH that runs script (sh) when the flash recipe's
        record guard checks a record: after flash's slot check, before its
        write. It stands in for another build or flash acting then."""
        shim = os.path.join(self.bin, "sha256sum")
        with open(shim, "w", encoding="utf-8") as f:
            f.write(f"#!/bin/sh\nif [ \"$1\" = -c ]; then {script}; fi\n"
                    f"exec {shutil.which('sha256sum')} \"$@\"\n")
        os.chmod(shim, 0o755)

    def _written(self, base):
        with open(self.env["FAKE_MEM"], encoding="utf-8") as f:
            return bytes.fromhex(json.load(f)[str(base)])

    def test_flash_never_reads_a_file_another_run_can_name(self):
        # A make in another PID namespace sharing the build directory can
        # have this make's process id too (here CM_MAKE_PID=4242), so its
        # size-check could replace an image named for that id after this one
        # checked it. Flash's image sits in a directory of its own run's
        # (mktemp -d), so a file another run writes at any name in the image
        # directory is
        # never programmed.
        board = "stm32h573i-dk"
        base, _ = slot(board)
        self._record(board)
        fw, hexfile = self.image(board)
        other = os.path.join(self.tmp, "other.bin")
        with open(other, "wb") as f:
            f.write(b"another run's image")
        self._on_record_check(f"cp '{other}' '{fw}/trusted-firmware.flash.held-4242.bin'")
        r = self.make("flash", f"BOARD={board}", f"FW_DIR={fw}", "-o", hexfile, "CM_MAKE_PID=4242",
                      f"CM_RECORD_DIR={self.records}", "CM_PROBE_SERIAL=SN1")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(self._written(base), bytes(range(256)) * 4)
        self.assertEqual(["trusted-firmware.flash.held-4242.bin"], [n for n in os.listdir(fw) if ".flash." in n])

    def test_a_flash_base_spelt_otherwise_flashes_the_checked_image(self):
        # FWHASH_BASE=134250496 is stm32h573i-dk's 0x08008000. Compared as a
        # string it would differ, and flash would read the HEX again, after
        # another build had replaced it. Compared as a number, flash programs
        # the image its check held.
        board = "stm32h573i-dk"
        base, _ = slot(board)
        self._record(board)
        fw, hexfile = self.image(board)
        other = os.path.join(self.tmp, "other.hex")
        with open(other, "w", encoding="ascii") as f:
            f.write(intel_hex(base, b"another build's image"))
        self._on_record_check(f"cp '{other}' '{hexfile}'")
        r = self.make("flash", f"BOARD={board}", f"FW_DIR={fw}", "-o", hexfile, f"FWHASH_BASE={base}",
                      f"CM_RECORD_DIR={self.records}", "CM_PROBE_SERIAL=SN1")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(self._written(base), bytes(range(256)) * 4)
        self.assertEqual([], [n for n in os.listdir(fw) if ".flash." in n])

    def test_a_flash_base_other_than_the_checked_one_is_refused(self):
        # An image checked from one base and written at another
        # is refused before any probe command, never written from the HEX.
        board = "stm32h573i-dk"
        self._record(board)
        before = self.calls()
        r = self.flash(board, "CM_PROBE_SERIAL=SN1", "FWHASH_BASE=0x08000000")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("REFUSED. stm32h573i-dk is written at 0x08008000, but its slot check reads the image "
                      "from FWHASH_BASE 0x08000000", r.stderr)
        self.assertEqual(self.calls(), before)

    def test_a_failed_goal_before_flash_leaves_no_image(self):
        # `make size-check coswid-ref flash` on a version 1 build stops at
        # coswid-ref's refusal, so an image size-check kept for flash would
        # be left behind. No image outlives the flash recipe that checked it.
        board = "stm32h573i-dk"
        fw, hexfile = self.image(board)
        r = self.make("size-check", "coswid-ref", "flash", f"BOARD={board}", f"FW_DIR={fw}", "-o", hexfile,
                      f"CM_RECORD_DIR={self.records}", "CM_PROBE_SERIAL=SN1")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("coswid-ref", r.stdout + r.stderr)
        self.assertEqual([], [n for n in os.listdir(fw) if ".flash." in n])

    def test_flash_checks_the_slot_itself(self):
        # flash holds the HEX to the slot in its own recipe, so
        # a make that skips size-check (here with -o) still writes nothing
        # outside the slot.
        board = "stm32h573i-dk"
        base, size = slot(board)
        self._record(board)
        before = self.calls()
        r = self.flash(board, "CM_PROBE_SERIAL=SN1", "-o", "size-check",
                       content=intel_hex(base + size, bytes(1)).encode("ascii"))
        self.assertNotEqual(r.returncode, 0)
        self.assertIn(f"does not fit the application slot of {board}", r.stdout)
        self.assertIn("failed its size check: nothing written", r.stderr)
        self.assertEqual(self.calls(), before)

    def test_a_hex_in_the_boot_trailer_stops_flash(self):
        # The slot's last TFW_BOOT_TRAILER_LEN (128) bytes are the boot
        # trailer, not the application's. The boundary is the board's slot as
        # the test knows it (stm32h573i-dk: 128 KiB at 0x08008000, a tfw-boot
        # row), not make's FW_SLOT_SIZE, the value under test: the last byte
        # before the trailer flashes and
        # the trailer's first byte is refused.
        board = "stm32h573i-dk"
        base, end = 0x08008000, 0x08008000 + 128 * 1024 - 128
        self._record(board)
        r = self.flash(board, "CM_PROBE_SERIAL=SN1", content=intel_hex(end - 1, b"\x5a").encode("ascii"))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        written = self._written(base)
        self.assertEqual((end - base, b"\x5a"), (len(written), written[-1:]))
        os.remove(self.env["FAKE_MEM"])
        r = self.flash(board, "CM_PROBE_SERIAL=SN1", content=intel_hex(end, bytes(1)).encode("ascii"))
        self.assertNotEqual(r.returncode, 0)
        self.assertIn(f"does not fit the application slot of {board}", r.stdout)
        self.assertFalse(os.path.exists(self.env["FAKE_MEM"]), "a HEX in the trailer was programmed")

    def test_a_tfm_non_secure_image_fills_its_whole_slot(self):
        # Under TFM_NS=1 TF-M's BL2 boots the image, which
        # carries no tfw-boot trailer, so the slot an mps2-an505 non-secure
        # image may fill is all of FWHASH_SIZE (128 KiB); the trailer stays
        # out of it only where tfw-boot boots the image.
        inc = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, inc, True)
        os.mkdir(os.path.join(inc, "psa"))
        open(os.path.join(inc, "psa", "client.h"), "w", encoding="utf-8").close()
        tfm = ["TFM_NS_CODE_START=0x28000000", "TFM_NS_CODE_SIZE=0x100000",
               "TFM_NS_DATA_START=0x28100000", "TFM_NS_DATA_SIZE=0x100000", "TFM_NS_INCLUDE=" + inc]
        for ns, size in (("1", 128 * 1024), ("0", 128 * 1024 - 128)):
            p = subprocess.run(["make", "-s", "--no-print-directory", "--eval", PRINT, "tfw-print-FW_SLOT_SIZE",
                                "BOARD=mps2-an505", "TFM_NS=" + ns] + tfm,
                               cwd=REPO, capture_output=True, text=True, check=False)
            self.assertEqual(0, p.returncode, p.stderr)
            self.assertEqual(str(size), p.stdout.strip(), "TFM_NS=" + ns)

    def test_flash_reads_the_hex_once(self):
        # A size-check before flash's own check would be a second read of the
        # HEX, which another build could replace between the two. Flash's one
        # check, on the one read it programs, is
        # the whole size-check: the size line is printed once.
        board = "stm32h573i-dk"
        self._record(board)
        r = self.flash(board, "CM_PROBE_SERIAL=SN1")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(1, len(re.findall(rf"^{board} +flash ", r.stdout, re.M)), r.stdout)

    def test_a_decimal_app_base_is_written_where_it_was_checked(self):
        # APP_BASE=32768 equals nrf54l15-dk's 0x00008000 as a
        # number, but J-Link Commander reads the bare digits as 0x32768. The
        # probe is given the one canonical 0x address the check compared.
        board = "nrf54l15-dk"
        base, _ = slot(board)
        self._record(board)
        r = self.flash(board, "CM_PROBE_SERIAL=SN1", f"APP_BASE={base}")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        with open(self.env["FAKE_MEM"], encoding="utf-8") as f:
            mem = json.load(f)
        self.assertEqual(bytes.fromhex(mem[str(base)]), bytes(range(256)) * 4)
        self.assertNotIn(str(0x32768), mem)

    def test_an_empty_tfm_ns_keeps_the_boot_trailer(self):
        # TF-M is selected only by TFM_NS=1; an empty TFM_NS
        # builds ordinary firmware, whose slot keeps the boot trailer out
        # (ATmega2560: 64 KiB less 128 bytes, as with TFM_NS=0).
        sizes = {}
        for ns in ("0", ""):
            p = subprocess.run(["make", "-s", "--no-print-directory", "--eval", PRINT, "tfw-print-FW_SLOT_SIZE",
                                "tfw-print-FWHASH_SIZE", "BOARD=atmega2560", "TFM_NS=" + ns],
                               cwd=REPO, capture_output=True, text=True, check=False)
            self.assertEqual(0, p.returncode, p.stderr)
            sizes[ns] = p.stdout.split()
        self.assertEqual(str(int(sizes[""][1], 0) - 128), sizes[""][0])
        self.assertEqual(sizes["0"], sizes[""])

    def test_a_tz_build_publishes_no_provenance(self):
        # A TZ=1 build is a split secure and non-secure image with no one
        # application slot, so FW_SLOT_SIZE is empty and fwhash.py has no
        # slot to read. It is refused before anything is staged.
        with tempfile.TemporaryDirectory() as d:
            rel = os.path.join(d, "rel")
            p = subprocess.run(["make", "-s", "--no-print-directory", "BUILD_DIR=" + os.path.join(d, "b"),
                                "REL_DIR=" + rel, "BOARD=mps2-an505", "TZ=1", "SOURCE_COMMIT=" + "1" * 40,
                                "provenance-one"], cwd=REPO, capture_output=True, text=True, check=False)
            self.assertNotEqual(0, p.returncode)
            self.assertIn("provenance: TZ=1 builds a split secure and non-secure image", p.stderr)
            self.assertFalse(os.path.exists(rel) and os.listdir(rel), "something was written beside the release")


class TestRecordWriteRestore(Bench):
    def cycle(self, board):
        b = BOARDS[board]
        r = self.make("board-record", f"BOARD={board}", "CM_PROBE_SERIAL=SN1", f"CM_RECORD_DIR={self.records}")
        self.assertEqual(r.returncode, 0, r.stderr)
        recs = [n for n in os.listdir(self.records) if n.endswith(".flash.bin")]
        self.assertEqual(len(recs), 1)
        rec = os.path.join(self.records, recs[0])
        self.assertTrue(recs[0].startswith(f"{board}-SN1-"))
        self.assertEqual(os.path.getsize(rec), b["total"])
        self.assertTrue(os.path.exists(rec + ".sha256"))

        # Another probe's serial has no record: refused.
        r = self.flash(board, "CM_PROBE_SERIAL=SN2")
        self.assertIn("REFUSED. No whole factory record", r.stderr)

        r = self.flash(board, "CM_PROBE_SERIAL=SN1")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("read back equal", r.stdout)

        # A record that no longer matches its SHA-256 is not one.
        with open(rec, "r+b") as f:
            f.write(b"\x00")
        r = self.flash(board, "CM_PROBE_SERIAL=SN1")
        self.assertIn("REFUSED. No whole factory record", r.stderr)
        r = self.make("board-restore", f"BOARD={board}", "CM_PROBE_SERIAL=SN1", f"BOARD_RESTORE_IMAGE={rec}")
        self.assertIn(f"is not {b['total']} bytes matching", r.stderr)
        with open(rec, "r+b") as f:
            f.write(b"\xff")

        # Another board's record name: refused.
        other = os.path.join(self.tmp, "other-SN1-20261021T000000Z.flash.bin")
        shutil.copy(rec, other)
        r = self.make("board-restore", f"BOARD={board}", "CM_PROBE_SERIAL=SN1", f"BOARD_RESTORE_IMAGE={other}")
        self.assertIn(f"is not a record of {board} with probe SN1", r.stderr)

        r = self.make("board-restore", f"BOARD={board}", "CM_PROBE_SERIAL=SN1", f"BOARD_RESTORE_IMAGE={rec}")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("back over the whole flash, read back equal", r.stdout)
        return self.calls()

    def test_stm32h573i_dk(self):
        calls = self.cycle("stm32h573i-dk")
        self.assertTrue(any(c.endswith("-ob displ") for c in calls))

    def test_nucleo_h563zi(self):
        calls = self.cycle("nucleo-h563zi")
        self.assertTrue(any(c.endswith("-ob displ") for c in calls))

    def test_rp2350_pico2w(self):
        calls = self.cycle("rp2350-pico2w")
        self.assertIn("picotool otp dump --ser SN1", calls)

    def test_nrf54l15_dk(self):
        self.cycle("nrf54l15-dk")
        uicr = [n for n in os.listdir(self.records) if n.endswith(".uicr.bin")]
        self.assertEqual(len(uicr), 1)
        self.assertEqual(os.path.getsize(os.path.join(self.records, uicr[0])), 4096)

    def test_frdm_mcxn947(self):
        calls = self.cycle("frdm-mcxn947")
        self.assertTrue(all(c.split()[1] in ("cmd", "load") for c in calls if c.startswith("pyocd")))


# picotool 2.1.1 takes the device selection last: `--ser <serial>` before the
# file or the command's options is refused. The stand-in refuses the same and
# hands an accepted call to the fake tool.
PICOTOOL_2_1_1 = """#!/usr/bin/env python3
import os, sys
args = sys.argv[1:]
if "--ser" in args and args[args.index("--ser") + 2:]:
    sys.stderr.write("ERROR: unexpected option: " + args[args.index("--ser") + 2] + "\\n")
    sys.exit(1)
os.execv(sys.argv[0] + ".fake", [sys.argv[0] + ".fake"] + args)
"""


class TestPicotoolArgOrder(Bench):
    def setUp(self):
        super().setUp()
        # A directory of its own, so the fake still knows itself as picotool.
        real = os.path.join(self.tmp, "real")
        os.mkdir(real)
        os.symlink(FAKE, os.path.join(real, "picotool"))
        stand_in = os.path.join(self.bin, "picotool")
        os.remove(stand_in)
        with open(stand_in, "w", encoding="utf-8") as f:
            f.write(PICOTOOL_2_1_1.replace('sys.argv[0] + ".fake"', repr(os.path.join(real, "picotool"))))
        os.chmod(stand_in, 0o755)

    def test_save_load_and_otp_dump_name_the_device_last(self):
        r = self.make("board-record", "BOARD=rp2350-pico2w", "CM_PROBE_SERIAL=SN1", f"CM_RECORD_DIR={self.records}")
        self.assertEqual(r.returncode, 0, r.stderr)
        r = self.flash("rp2350-pico2w", "CM_PROBE_SERIAL=SN1")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("read back equal", r.stdout)
        calls = [c for c in self.calls() if c.startswith("picotool")]
        self.assertEqual([c.split()[1] for c in calls], ["otp", "save", "load", "save"])
        for c in calls:
            self.assertTrue(c.endswith(" --ser SN1"), c)


if __name__ == "__main__":
    unittest.main()
