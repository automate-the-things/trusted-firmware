# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for test/integration/esp32/qemu_test.py's pure helpers (make scripts-test).

Every verdict `make esp32-qemu-test` gives rests on a few helpers that otherwise
only run inside that QEMU job: the DeviceID point and CDI fingerprint the app
must log, the ESP-IDF partition table, the QEMU eFuse file's key blocks and the
boot log's lines. The harness is loaded with ESP-IDF's and esptool's modules
stubbed, so no ESP-IDF, esptool or QEMU is needed; the class skips without
`cryptography`, which the harness imports itself.

ESP32_QEMU_TEST_SCRIPT names another copy of the harness to load instead, for
a scratch mutation run.
"""

import hashlib
import hmac
import importlib.util
import os
import re
import struct
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
SCRIPT = os.environ.get("ESP32_QEMU_TEST_SCRIPT") or os.path.join(
    REPO, "test", "integration", "esp32", "qemu_test.py")
SEED_TEST = os.path.join(REPO, "test", "unit", "test_deviceid_p256.c")

try:
    # Imported here, before sys.modules is patched, so the patch's restore
    # does not drop them: the Rust bindings initialise once per process.
    from cryptography.hazmat.primitives import serialization  # noqa: F401
    from cryptography.hazmat.primitives.asymmetric import ec  # noqa: F401
    HAVE_CRYPTOGRAPHY = True
except ImportError:
    HAVE_CRYPTOGRAPHY = False


def load_harness(idf_path):
    """The harness as a module, its ESP-IDF, esptool and l0_seal imports stubbed."""
    qemu_ext = types.ModuleType("idf_py_actions.qemu_ext")
    qemu_ext.QEMU_TARGETS = {}
    bin_image = types.ModuleType("esptool.bin_image")
    bin_image.LoadFirmwareImage = None
    stubs = {
        "idf_py_actions": types.ModuleType("idf_py_actions"),
        "idf_py_actions.qemu_ext": qemu_ext,
        "esptool": types.ModuleType("esptool"),
        "esptool.bin_image": bin_image,
        "l0_seal": types.ModuleType("l0_seal"),
    }
    spec = importlib.util.spec_from_file_location("esp32_qemu_test", SCRIPT)
    mod = importlib.util.module_from_spec(spec)
    with mock.patch.dict(os.environ, {"IDF_PATH": idf_path}), \
            mock.patch.dict(sys.modules, stubs), \
            mock.patch.object(sys, "path", list(sys.path)):
        spec.loader.exec_module(mod)
    return mod


def seed_pub():
    """SEED_PUB's 64 bytes, as test/unit/test_deviceid_p256.c spells them."""
    text = Path(SEED_TEST).read_text()
    body = re.search(r"SEED_PUB\[64\] = \{([^}]*)\}", text).group(1)
    return bytes(int(b, 16) for b in re.findall(r"0x([0-9A-Fa-f]{2})", body))


def entry(label, off, size):
    """One 32-byte ESP-IDF partition table entry: an app, factory subtype."""
    return struct.pack("<2sBBII16sI", b"\xaa\x50", 0, 0, off, size, label, 0)


@unittest.skipUnless(HAVE_CRYPTOGRAPHY, "the harness needs cryptography")
class TestEsp32QemuHelpers(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.h = load_harness(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def efuse(self, words):
        path = Path(self.tmp.name) / "efuse.bin"
        path.write_bytes(struct.pack("<84I", *words))
        return self.h.efuse_keys(path)

    # (1) the DeviceID point is the C test's literal
    def test_deviceid_point_is_the_c_tests_seed_pub(self):
        want = seed_pub()
        self.assertEqual(len(want), 64)
        self.assertEqual(self.h.UDS, bytes(range(32)))
        self.assertEqual(self.h.DEVICEID_PUB, want)
        self.assertEqual(self.h.deviceid_point(self.h.UDS), want)
        self.assertEqual(self.h.deviceid_fingerprint(want),
                         hashlib.sha256(want).hexdigest()[:32])

    # (2) the CDI fingerprint is HMAC(HMAC(UDS, m), label)
    def test_cdi_fingerprint_is_the_hmac_of_the_cdi(self):
        uds = self.h.UDS
        got = []
        for m in (bytes(32), bytes(range(1, 33))):
            cdi = hmac.new(uds, m, hashlib.sha256).digest()
            want = hmac.new(cdi, b"tfw-cdi-fingerprint-v1", hashlib.sha256).hexdigest()[:32]
            self.assertEqual(self.h.cdi_fingerprint(uds, m), want)
            got.append(want)
        self.assertNotEqual(got[0], got[1])

    # (3) the partition table stops at the first non-entry
    def test_partitions_stop_at_the_padding(self):
        table = (entry(b"factory", 0x10000, 0x100000)
                 + entry(b"ota_0", 0x110000, 0x80000)
                 + b"\xff" * 32
                 + entry(b"late", 0x200000, 0x1000)
                 + b"\xff" * 64)
        self.assertEqual(self.h.partitions(table), {
            "factory": (0x10000, 0x100000),
            "ota_0": (0x110000, 0x80000),
        })

    # (4) eFuse key words, one bit or nibble at a time
    def test_efuse_keys_of_a_blank_file(self):
        for key in self.efuse([0] * 84):
            self.assertEqual(key, (0, False, False, False, bytes(32)))

    def test_efuse_key_purposes_land_on_their_keys(self):
        # KEY_PURPOSE_0/1 are word 2's top nibbles, 2..5 word 3's low ones
        places = [(2, 24), (2, 28), (3, 0), (3, 4), (3, 8), (3, 12)]
        for n, (word, shift) in enumerate(places):
            w = [0] * 84
            w[word] = (n + 9) << shift
            got = [k[0] for k in self.efuse(w)]
            self.assertEqual(got, [n + 9 if i == n else 0 for i in range(6)], f"KEY_PURPOSE_{n}")

    def test_efuse_rd_dis_bit_n_read_protects_key_n_only(self):
        for n in range(6):
            w = [0] * 84
            w[1] = 1 << n
            got = [k[1] for k in self.efuse(w)]
            self.assertEqual(got, [i == n for i in range(6)], f"RD_DIS bit {n}")

    def test_efuse_wr_dis_bits_map_to_key_n(self):
        for n in range(6):
            w = [0] * 84
            w[0] = 1 << (23 + n)
            got = [(k[2], k[3]) for k in self.efuse(w)]
            self.assertEqual(got, [(i == n, False) for i in range(6)], f"WR_DIS bit {23 + n}")
            w[0] = 1 << (8 + n)
            got = [(k[2], k[3]) for k in self.efuse(w)]
            self.assertEqual(got, [(False, i == n) for i in range(6)], f"WR_DIS bit {8 + n}")

    def test_efuse_key_bytes_come_from_words_28_plus_8n(self):
        w = [0] * 84
        for i in range(28, 76):
            w[i] = 0x01010101 * (i - 27)
        for n, key in enumerate(self.efuse(w)):
            self.assertEqual(key[4], struct.pack("<8I", *w[28 + 8 * n:36 + 8 * n]), f"key {n}")
            self.assertEqual(key[4][0], 8 * n + 1)
        self.assertEqual(w[76:], [0] * 8)

    def test_the_fused_secure_version_counts_its_own_bits(self):
        path = Path(self.tmp.name) / "efuse-sv.bin"
        for word, want in ((0, 0), (1 << 14, 1), (0b11 << 14, 2), (0xffff << 14, 16),
                           (0xffffffff & ~(0xffff << 14), 0)):
            w = [0] * 84
            w[4] = word
            path.write_bytes(struct.pack("<84I", *w))
            self.assertEqual(self.h.fused_secure_version(path), want, f"word 4 {word:#010x}")
        w = [0xffffffff] * 84
        w[4] = 0
        path.write_bytes(struct.pack("<84I", *w))
        self.assertEqual(self.h.fused_secure_version(path), 0, "the other words")

    # The provisioning image's operator key is the one the harness signs with.
    def test_the_operator_key_is_the_one_the_makefile_bakes(self):
        text = Path(REPO, "mk", "arch", "esp32-targets.mk").read_text()
        baked = re.search(r"^ESP_QEMU_OPERATOR := ([0-9a-f]{128})$", text, re.M).group(1)
        pub = ec.derive_private_key(self.h.OPERATOR_KEY, ec.SECP256R1()).public_key().public_numbers()
        self.assertEqual(baked, f"{pub.x:064x}{pub.y:064x}")

    def test_a_bound_block_changes_in_its_tag_and_crc_alone(self):
        baked = bytes(range(192))
        bound = bytearray(baked)
        bound[132:164] = hmac.new(self.h.UDS, b"tfw-opsess-v1" + baked[68:132], hashlib.sha256).digest()
        bound[190:192] = b"\xaa\xbb"
        self.assertEqual(self.h.bound_block(baked, bytes(bound), self.h.UDS), "")
        for i in range(190):
            bad = bytearray(bound)
            bad[i] ^= 1
            with self.subTest(byte=i):
                self.assertRegex(self.h.bound_block(baked, bytes(bad), self.h.UDS),
                                 "^the tag " if 132 <= i < 164 else "^a byte ")
        self.assertRegex(self.h.bound_block(baked, bytes(bound), bytes(32)), "^the tag ")

    # (5) the boot log's lines, in boot order
    def test_boot_facts_of_two_boots(self):
        m1, m2 = "a" * 64, "b" * 64
        log = "\n".join([
            f"tfw-l0: app at 0x10000 verified, measurement {m1}",
            "tfw-id: cdi hmac-fingerprint=" + "1" * 32,
            "tfw-id: deviceid p256 sha256(x||y)=" + "2" * 32 + " from eFuse BLOCK4",
            "tfw-eth: link up, address 192.0.2.15, wire on tcp/21574",
            "tfw-l0: app at 0x110000 verified, measurement " + "c" * 63,
            f"tfw-l0: app at 0x110000 verified, measurement {m2}",
            "tfw-id: cdi hmac-fingerprint=" + "3" * 32,
            "tfw-id: deviceid p256 sha256(x||y)=" + "4" * 32 + " from eFuse BLOCK5",
            "tfw-eth: link up, address 192.0.2.16, wire on tcp/21575",
        ]) + "\n"
        self.assertEqual(self.h.boot_facts(log), {
            "measurement": [m1, m2],
            "cdi": ["1" * 32, "3" * 32],
            "deviceid": ["2" * 32, "4" * 32],
            "wire": ["21574", "21575"],
        })

    # (6) the two logs' lines every OTA step's verdict reads
    def test_ota_slots_are_the_info_lines_in_order(self):
        m1, m2 = "a" * 64, "b" * 64
        path = Path(self.tmp.name) / "ota.log"
        path.write_text("\n".join([
            f"ota: slot 0 state 2 version 1 floor 0 flags 0x00 measurement {m1}",
            "wirecheck: ota: 9 commands in 1s",
            "ota: slot 1 state 3 version 0 floor 0 flags 0x00 measurement " + "c" * 63,
            f"ota: slot 1 state 3 version 12 floor 10 flags 0x1f measurement {m2}",
        ]) + "\n")
        self.assertEqual(self.h.ota_slots(path), [(0, 2, 1, 0, 0, m1), (1, 3, 12, 10, 0x1f, m2)])

    def test_ota_info_is_the_running_slots_last_line(self):
        path = Path(self.tmp.name) / "info.log"
        lines = [f"ota: slot {slot} state {st} version {v} floor 2 flags 0x04 measurement {m * 64}"
                 for slot, st, v, m in ((0, 2, 1, "a"), (0, 3, 2, "b"), (1, 2, 3, "c"))]
        with mock.patch.object(self.h, "wirecheck", lambda *a: 0):
            path.write_text("\n".join(lines) + "\n")
            self.assertEqual(self.h.ota_info("wc", 1, path), (3, 2, 2, 4, "b" * 64))
            path.write_text(lines[2] + "\n")
            with self.assertRaisesRegex(self.h.Failure, "^no OTA_INFO line for the running slot"):
                self.h.ota_info("wc", 1, path)

    def test_verified_is_each_app_and_its_measurement(self):
        m1, m2 = "a" * 64, "b" * 64
        path = Path(self.tmp.name) / "boot.log"
        path.write_text(f"tfw-l0: app at 0x20000 verified, measurement {m1}\n"
                        "tfw-l0: app at 0x1a0000 failed verification\n"
                        f"tfw-l0: app at 0x1a0000 verified, measurement {m2}\n")
        self.assertEqual(self.h.verified(path), [("20000", m1), ("1a0000", m2)])


class TestEsp32QemuParts(unittest.TestCase):
    """--part (#1535): CI's legs each run some parts; with none, all run, and
    a selector that would run nothing fails rather than passes."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.h = load_harness(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_split_parts_takes_the_selector_out_of_the_arguments(self):
        argv, parts = self.h.split_parts(["q.py", "out", "esp32c3", "wc", "se", "--part=ota,gate"])
        self.assertEqual(argv, ["q.py", "out", "esp32c3", "wc", "se"])
        self.assertEqual(parts, {"ota", "gate"})
        argv, parts = self.h.split_parts(["q.py", "--part=prov", "out", "esp32c3", "--part=ota"])
        self.assertEqual(argv, ["q.py", "out", "esp32c3"])
        self.assertEqual(parts, {"prov", "ota"})

    def test_no_selector_runs_every_part(self):
        _, parts = self.h.split_parts(["q.py", "out", "esp32", "wc", "se"])
        self.assertIsNone(parts)
        every = {"ota", "ota-rounds", "ota-confirm", "gate", "prov"}
        self.assertEqual(self.h.parts_to_run(None, "esp32", None), every)
        self.assertEqual(set(self.h.PARTS), every)

    def test_each_round_runs_in_one_ota_part(self):
        names = [n for n, _ in self.h.ROUNDS]
        self.assertEqual(names, ["unauthorized", "rollback", "confirmed", "unchanged", "forged"])
        self.assertEqual({p for _, p in self.h.ROUNDS}, set(self.h.OTA_PARTS) - {"ota"})

    def test_named_parts_run_alone(self):
        self.assertEqual(self.h.parts_to_run({"gate"}, "esp32", None), {"gate"})
        self.assertEqual(self.h.parts_to_run({"prov", "ota"}, "esp32c3", Path("p")), {"prov", "ota"})

    def test_a_selector_that_runs_nothing_fails(self):
        for asked, prov in (({""}, None), ({"boot"}, None), ({"ota", "OTA"}, None), ({"prov"}, None)):
            with self.subTest(asked=asked):
                with self.assertRaises(self.h.Failure):
                    self.h.parts_to_run(asked, "esp32", prov)


class TestEsp32QemuMainParts(unittest.TestCase):
    """main() under --part (#1535): the steps each selection runs, its QEMU
    steps stubbed. With no --part every step runs, provisioning last; the
    ota part's own locals (its partition table) cannot reach the selection."""

    STEPS = ("boots", "gate", "ota_session", "stage_release_1", "ota_rounds", "provisioning")

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.h = load_harness(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_main(self, asked):
        """main() on a machine with a UDS and a <prov-build-out>: the steps
        it ran, in order, and the last line it logged."""
        h = self.h
        out = Path(self.tmp.name, "build", "out")
        (out / "idf").mkdir(parents=True, exist_ok=True)
        (out / "idf" / "trusted-firmware.bin").write_bytes(b"\x00" * 64)
        machine = next(m for m, c in sorted(h.MACHINES.items()) if c["identity"])
        ran, logged = [], []

        def step(name):
            return lambda *a, **k: ran.append(name)

        asymmetric = types.ModuleType("cryptography.hazmat.primitives.asymmetric")
        asymmetric.ec = mock.MagicMock()
        crypto = {name: types.ModuleType(name) for name in (
            "cryptography", "cryptography.hazmat", "cryptography.hazmat.primitives")}
        crypto["cryptography.hazmat.primitives.asymmetric"] = asymmetric
        image = types.SimpleNamespace(stored_digest=b"\x00" * 32, data_length=0x100)
        patches = {name: step(name) for name in self.STEPS}
        patches.update(
            ARGV=["qemu_test.py", str(out), machine, "wc", "suit-emit", str(out.parent / "prov"),
                  str(out.parent / "app"), str(out.parent / "opsess")],
            PARTS_ASKED=asked,
            LoadFirmwareImage=lambda *a: image,
            make_flash=lambda out, machine, path: path.write_bytes(b"\xff" * 0x20000),
            provision_efuses=lambda work, *a: work / "efuse.bin",
            partitions=lambda raw: {"ota_0": (0x10000, 0x8000), "ota_1": (0x18000, 0x8000),
                                    "otadata": (0xd000, 0x2000)},
            image_key_path=lambda: Path("image-key.pem"),
            l0_seal=types.SimpleNamespace(load_p256=lambda path: "image-key"),
            log=logged.append,
        )
        with mock.patch.dict(sys.modules, crypto), mock.patch.multiple(h, **patches):
            h.main()
        return ran, logged[-1]

    def test_no_part_runs_every_step_provisioning_last(self):
        ran, last = self.run_main(None)
        self.assertEqual(ran, ["boots", "gate", "ota_session", "ota_rounds", "provisioning"])
        self.assertEqual(last, "green")

    def test_each_part_runs_its_steps_alone(self):
        rounds = ["boots", "stage_release_1", "ota_rounds"]
        for asked, want in (({"ota"}, ["boots", "ota_session"]),
                            ({"ota-rounds"}, rounds),
                            ({"ota-confirm"}, rounds),
                            ({"ota-rounds", "ota-confirm"}, rounds),
                            ({"ota", "ota-confirm"}, ["boots", "ota_session", "ota_rounds"]),
                            ({"gate"}, ["gate"]),
                            ({"prov"}, ["provisioning"]),
                            ({"ota", "prov"}, ["boots", "ota_session", "provisioning"])):
            with self.subTest(asked=asked):
                ran, last = self.run_main(asked)
                self.assertEqual(ran, want)
                self.assertEqual(last, "green")


if __name__ == "__main__":
    unittest.main()
