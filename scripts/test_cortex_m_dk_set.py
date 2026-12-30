# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for the signed bench set of cortex-m-dk-image (make scripts-test). No cross compiler.

cortex-m-dk-image builds tfw-boot and the application, takes their raw images
and tfw-boot's symbols, and runs cm-dk-set: sign, pack, check. These run
cm-dk-set itself on small blobs in the place of the two builds, with the host's
objcopy, then cm-dk-verify on a set with one byte changed.
"""

import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

BOARD = "rp2350-pico2w"
BOARDS = (BOARD, "stm32h573i-dk", "nucleo-h563zi", "frdm-mcxn947")

# The Pico 2 W's map, by literal: its three parts, and the slot's length.
BOOT, APP, PLATFORM = 0x10000000, 0x10008000, 0x103FF000
SLOT = 0x20000
TRAILER = SLOT - 128

# The blobs, and where tfw-boot's two slots lie in its own.
KEY, UDS = 0x200, 0x280
BOOT_BIN = bytes(range(256)) * 2 + b"\xff" * 64 + b"k" * 64 + b"\xff" * 32 + b"u" * 40
APP_BIN = b"application " * 40


def hex_record(addr, rtype, data):
    rec = bytes((len(data), addr >> 8 & 0xFF, addr & 0xFF, rtype)) + data
    return ":%s%02X" % (rec.hex().upper(), -sum(rec) & 0xFF)


def rewrite(path, change):
    """Pass each data record of an Intel HEX, as (address, bytes), through change; checksums are kept right."""
    out, ext = [], 0
    with open(path, encoding="ascii") as f:
        for line in f.read().splitlines():
            rec = bytes.fromhex(line[1:])
            at, rtype, data = rec[1] << 8 | rec[2], rec[3], rec[4:-1]
            if rtype in (2, 4):
                ext = int.from_bytes(data, "big") << (4 if rtype == 2 else 16)
            elif rtype == 0:
                data = change(ext + at, data)
            out.append(hex_record(at, rtype, data))
    with open(path, "w", encoding="ascii") as f:
        f.write("\n".join(out) + "\n")


def change_byte(path, addr):
    """Flip one bit of the byte at addr."""
    hits = []

    def flip(at, data):
        if not 0 <= addr - at < len(data):
            return data
        hits.append(at)
        i = addr - at
        return data[:i] + bytes((data[i] ^ 0x01,)) + data[i + 1:]

    rewrite(path, flip)
    assert len(hits) == 1, "%d records name 0x%08X" % (len(hits), addr)


class BenchSet(unittest.TestCase):
    """One set per board, made once; each test changes its own copy."""

    @classmethod
    def setUpClass(cls):
        cls.top = tempfile.mkdtemp(prefix="dk-set-")
        cls.addClassCleanup(shutil.rmtree, cls.top)
        cls.made = {}
        for board, base in zip(BOARDS, (BOOT, 0x08000000, 0x08000000, 0x10000000)):
            d = os.path.join(cls.top, board)
            os.makedirs(d)
            nm = "%08x R tfw_boot_p256_key\n%08x r uds_slot.lto_priv.0\n" % (base + KEY, base + UDS)
            for name, data in (("tfw-boot.bin", BOOT_BIN), ("tfw-boot.nm", nm.encode()),
                               ("trusted-firmware.bin", APP_BIN)):
                with open(os.path.join(d, name), "wb") as f:
                    f.write(data)
            cls.made[board] = cls.goal("cm-dk-set", d, board)

    @classmethod
    def goal(cls, goal, d, board=BOARD):
        return subprocess.run(
            ["make", "--no-print-directory", goal, "BOARD=" + board, "CRYPTO=soft", "SOFT_ID=p256",
             "BUILD_DIR=" + os.path.join(cls.top, "build"), "CM_DK_DIR=" + d, "ARCH_OBJCOPY=objcopy"],
            cwd=ROOT, capture_output=True, text=True, check=False)

    def copy(self, board=BOARD):
        self.assertEqual(self.made[board].returncode, 0, self.made[board].stderr)
        d = tempfile.mkdtemp(prefix="copy-", dir=self.top)
        shutil.copytree(os.path.join(self.top, board), d, dirs_exist_ok=True)
        return d

    def refused(self, d, why, which="bench.hex", board=BOARD):
        r = self.goal("cm-dk-verify", d, board)
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn(why, r.stderr)
        self.assertIn("cm-dk-verify: %s is not a set of %s this build made" % (which, board), r.stderr)

    def test_each_board_s_set_is_made_and_verifies(self):
        for board in BOARDS:
            with self.subTest(board=board):
                r = self.made[board]
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertIn("%s: bench.hex and bench-unprovisioned.hex are the build's" % board, r.stdout)

    def test_the_nucleo_set_is_built_and_signed(self):
        # The STM32H5's map with this board's id: a set of the STM32H573I-DK's
        # differs in its trailer, so neither board's boot takes the other's.
        board, app, platform = "nucleo-h563zi", 0x08008000, 0x080FE000
        d = self.copy(board)
        seen = {}

        def look(at, data):
            seen.update(zip(range(at, at + len(data)), data))
            return data

        rewrite(os.path.join(d, "bench.hex"), look)
        self.assertEqual(bytes(seen[app + i] for i in range(len(APP_BIN))), APP_BIN)
        self.assertEqual(seen[app + TRAILER + 6], 0x47)
        self.assertEqual((min(seen), max(seen)), (0x08000000, platform + 191))
        for what, addr, why in (
                ("the application", app, "REFUSED: the application is not the build's"),
                ("the board id", app + TRAILER + 6, "REFUSED: the trailer is not for this board"),
                ("the signature", app + TRAILER + 48,
                 "REFUSED: the application's signature does not verify under tfw-boot's key"),
                ("the pinned hash", platform + 8, "REFUSED: tfw-boot does not read the platform block")):
            with self.subTest(what=what):
                d = self.copy(board)
                change_byte(os.path.join(d, "bench.hex"), addr)
                self.refused(d, why, board=board)

    def test_a_missing_slot_names_the_symbol_listing(self):
        d = self.copy()
        nm = os.path.join(d, "tfw-boot.nm")
        with open(nm, "w", encoding="ascii") as f:
            f.write("%08x R tfw_boot_p256_key\n" % (BOOT + KEY))
        r = self.goal("cm-dk-set", d)
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("cm_image: %s has no slot uds_slot to provision" % nm, r.stderr)

    def test_an_unchanged_copy_verifies(self):
        r = self.goal("cm-dk-verify", self.copy())
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_a_changed_byte_is_refused(self):
        other = "REFUSED: tfw-boot is not the build's outside its slots"
        pin = "REFUSED: the platform block does not pin tfw-boot's key"
        unread = "REFUSED: tfw-boot does not read the platform block"
        padding = "REFUSED: the slot is not erased between the application and its trailer"
        signature = "REFUSED: the application's signature does not verify under tfw-boot's key"
        cases = {
            "tfw-boot's first byte": (BOOT, other),
            "tfw-boot's last byte": (BOOT + len(BOOT_BIN) - 1, other),
            "the key": (BOOT + KEY, pin),
            "the UDS": (BOOT + UDS, "REFUSED: not the addresses and the DeviceID of this set"),
            "the application": (APP + len(APP_BIN) // 2, "REFUSED: the application is not the build's"),
            "the padding": (APP + len(APP_BIN), padding),
            "the padding's last byte": (APP + TRAILER - 1, padding),
            "the trailer's magic": (APP + TRAILER, "REFUSED: the application has no trailer tfw-boot reads"),
            "the board id": (APP + TRAILER + 6, "REFUSED: the trailer is not for this board"),
            "the image version": (APP + TRAILER + 9, signature),
            "the measurement": (APP + TRAILER + 16, "REFUSED: the trailer does not measure the application"),
            "the signature": (APP + TRAILER + 48, signature),
            "the trailer's last byte": (APP + SLOT - 1, "REFUSED: the application has no trailer tfw-boot reads"),
            "the platform block's flags": (PLATFORM + 5, unread),
            "the pinned hash": (PLATFORM + 8, unread),
            "the platform block's CRC": (PLATFORM + 191, unread),
        }
        for what, (addr, why) in cases.items():
            with self.subTest(what=what):
                d = self.copy()
                change_byte(os.path.join(d, "bench.hex"), addr)
                self.refused(d, why)

    def test_a_uds_in_the_unprovisioned_set_is_refused(self):
        d = self.copy()
        change_byte(os.path.join(d, "bench-unprovisioned.hex"), BOOT + UDS)
        self.refused(d, "REFUSED: tfw-boot is not the build's outside its slots", "bench-unprovisioned.hex")

    def test_an_application_signed_by_another_key_is_refused(self):
        # cm_image's own app-otherkey.bin: whole, and signed by a key tfw-boot
        # does not hold.
        d = self.copy()
        with open(os.path.join(d, "app-otherkey.bin"), "rb") as f:
            app = f.read()
        rewrite(os.path.join(d, "bench.hex"),
                lambda at, data: app[at - APP:at - APP + len(data)] if 0 <= at - APP < SLOT else data)
        self.refused(d, "REFUSED: the application's signature does not verify under tfw-boot's key")

    def test_a_set_of_another_build_is_refused(self):
        d = self.copy()
        with open(os.path.join(d, "trusted-firmware.bin"), "ab") as f:
            f.write(b"\xff")
        self.refused(d, "REFUSED: the trailer does not measure the application")


if __name__ == "__main__":
    unittest.main()
