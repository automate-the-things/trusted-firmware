# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""The ATmega328P's rows, as mk/firmware.mk reads them (make scripts-test). No network.

Owner ruling 2026-10-17 (m522, item 79): the ATmega328P is supported only with a
secure element. These ask the build itself -- board-tiers, firmware-matrix-list
and a refused CRYPTO=soft -- so a profile that brings a soft 328P row back fails
here, without the AVR toolchain, before firmware-matrix ever builds it.
"""
import os
import subprocess
import unittest
from unittest import mock

from test_build_dirs import SCRUB

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# The caller's build flags and make state, and the switches beside them that
# choose a board's rows or an image's sources: a row is what the makefiles say.
CALLER_ENV = SCRUB + ("ALIAS_UCCS_V3", "ARCH_BUS_SRCS", "ARCH_FW_SRCS", "ARCH_OTA_SRCS",
                      "BOARD_FEATURES_ON", "BOARD_OTA_GATE_SRCS", "BOARD_REFUSED_TIERS",
                      "BOARD_ROWS", "BOARD_SOFT_ID", "BOARD_TIERS", "BOOT_SECTION",
                      "ETH_MAC", "HSM", "OTA_MANIFEST", "TFM_NS")


def make(*args):
    return make_exporting({}, *args)


def make_exporting(exported, *args):
    """make in the caller's environment without CALLER_ENV, and with exported."""
    env = {k: v for k, v in os.environ.items() if k not in CALLER_ENV}
    env.update(exported)
    return subprocess.run(["make", "-s", "--no-print-directory", "-C", ROOT] + list(args),
                          capture_output=True, text=True, check=False, env=env)


class NanoRowsTest(unittest.TestCase):
    def test_the_nanos_one_tier_is_the_element(self):
        got = make("board-tiers", "BOARD=atmega328p")
        self.assertEqual(0, got.returncode, got.stderr)
        self.assertEqual("atecc608a", got.stdout.strip())

    def test_the_matrix_builds_no_soft_nano(self):
        got = make("firmware-matrix-list")
        self.assertEqual(0, got.returncode, got.stderr)
        nano = [line.split() for line in got.stdout.splitlines() if line.startswith("atmega328p ")]
        # The element tier, the same with Ethernet on either shield (#55 Q1, owner rulings of 2026-10-17),
        # and its provisioning image (#1895).
        self.assertEqual([["atmega328p", "atecc608a"],
                          ["atmega328p", "atecc608a", "ETH=1"],
                          ["atmega328p", "atecc608a", "ETH=1", "ETH_CHIP=w5500"],
                          ["atmega328p", "atecc608a", "PROVISION=1"]], nano)

    def test_the_matrix_builds_no_ethernet_on_the_atmega32u4(self):
        # ETH=1 links for this board, but its profile names no such row (docs/boards/atmega32u4.md).
        got = make("firmware-matrix-list")
        self.assertEqual(0, got.returncode, got.stderr)
        rows = [line.split() for line in got.stdout.splitlines() if line.startswith("atmega32u4 ")]
        self.assertEqual([["atmega32u4", "soft"], ["atmega32u4", "atecc608a"]], rows)

    def test_crypto_soft_on_the_nano_is_refused(self):
        got = make("board-tiers", "BOARD=atmega328p", "CRYPTO=soft")
        self.assertNotEqual(0, got.returncode)
        self.assertIn("CRYPTO=soft is refused on atmega328p", got.stderr)

    def test_crypto_auto_on_the_nano_is_refused(self):
        got = make("board-tiers", "BOARD=atmega328p", "CRYPTO=auto")
        self.assertNotEqual(0, got.returncode)
        self.assertIn("CRYPTO=auto is refused on atmega328p", got.stderr)

    def test_the_mega_keeps_its_soft_and_auto_tiers(self):
        got = make("board-tiers", "BOARD=atmega2560", "CRYPTO=soft")
        self.assertEqual(0, got.returncode, got.stderr)
        self.assertEqual(["soft", "atecc608a", "auto"], got.stdout.split())


class ProvisioningRowsTest(unittest.TestCase):
    # Issue #1895: firmware-matrix size-checks every row it lists, so a row is
    # what holds a board's provisioning image to its budget.
    def test_the_two_element_boards_build_their_provisioning_image(self):
        got = make("firmware-matrix-list")
        self.assertEqual(0, got.returncode, got.stderr)
        jigs = sorted(line.split() for line in got.stdout.splitlines()
                      if "PROVISION=1" in line.split())
        self.assertEqual([["atmega2560", "atecc608a", "PROVISION=1"],
                          ["atmega328p", "atecc608a", "PROVISION=1"]], jigs)


class MeasureSoftCSRTest(unittest.TestCase):
    # MEASURE_SOFT_CSR=1 (issue #53 T3) measures the one soft AVR row left.
    def test_it_measures_the_megas_soft_row(self):
        got = make("board-tiers", "BOARD=atmega2560", "CRYPTO=soft", "MEASURE_SOFT_CSR=1")
        self.assertEqual(0, got.returncode, got.stderr)

    def test_it_is_refused_on_the_nano(self):
        got = make("board-tiers", "BOARD=atmega328p", "MEASURE_SOFT_CSR=1")
        self.assertNotEqual(0, got.returncode)
        self.assertIn("MEASURE_SOFT_CSR=1 is refused on atmega328p", got.stderr)

    def test_it_is_refused_on_the_megas_other_tiers(self):
        got = make("board-tiers", "BOARD=atmega2560", "CRYPTO=atecc608a", "MEASURE_SOFT_CSR=1")
        self.assertNotEqual(0, got.returncode)
        self.assertIn("MEASURE_SOFT_CSR=1 measures CRYPTO=soft, not CRYPTO=atecc608a", got.stderr)


# The network sources an AVR image links, by the link it speaks. The firmware
# brings no IP stack: the WIZnet chip runs TCP/IP, and src/net/ only drives it
# (docs/ethernet-transport/engineering.md). A source added to an Ethernet row,
# an IP stack above all, changes one of these lists and fails here.
SERIAL_NET = ["src/proto/crc16.c", "src/proto/frame.c", "src/proto/link_serial.c",
              "src/proto/transport.c"]


def eth_net(chip, dhcp):
    return sorted(["src/net/dhcp.c" if dhcp else "src/net/dhcp_none.c",
                   "src/net/netcfg.c", "src/net/%s.c" % chip, "src/net/w5x00.c",
                   "src/proto/crc16.c", "src/proto/frame.c", "src/proto/link_eth.c",
                   "src/proto/transport.c"])


# Words that name an IP stack's parts, wherever a source sits in the tree.
STACK_WORDS = ("lwip", "uip", "tcp", "udp", "ipv4", "ipv6", "arp", "icmp", "dns", "socket")


# Vendored code, listed whatever its name: a stack whose files no word above
# matches is still a source here.
VENDORED_DIRS = ("src/third_party/", "third_party/", "test/third_party/")

# What a row may link from them, by board and tier: micro-ecc where the image
# carries the soft root. A row not named here links none.
VENDORED = {("atmega2560", "soft"): ["src/third_party/micro-ecc/uECC.c"],
            ("atmega2560", "auto"): ["src/third_party/micro-ecc/uECC.c"]}


def listed_sources(srcs):
    return sorted(s for s in srcs
                  if s.startswith(("src/net/", "src/proto/") + VENDORED_DIRS)
                  or any(w in os.path.basename(s).lower() for w in STACK_WORDS))


def avr_rows():
    got = make("firmware-matrix-list")
    if got.returncode != 0:
        raise AssertionError(got.stderr)
    rows = [line.split() for line in got.stdout.splitlines()]
    return [r for r in rows if r and r[0].startswith(("atmega", "attiny"))]


class NetworkSourcesTest(unittest.TestCase):
    # Issue #55: the "no IP stack" requirement, pinned on what each row links.
    # The expectation is written here and never asked of the build, so a wrong
    # default or a wrong driver differs from it.
    # The ATmega2560 defaults to ETH=1, so its rows without ETH= are Ethernet rows.
    ETH_DEFAULT = ("atmega2560",)

    def is_ethernet(self, board, flags):
        return "ETH=1" in flags or ("ETH=0" not in flags and board in self.ETH_DEFAULT)

    def assert_links(self, row, net):
        board, tier, flags = row[0], row[1], row[2:]
        got = make("firmware-srcs", "BOARD=" + board, "CRYPTO=" + tier, *flags)
        self.assertEqual(0, got.returncode, got.stderr)
        self.assertEqual(sorted(net + VENDORED.get((board, tier), [])),
                         listed_sources(got.stdout.split()))

    def test_every_avr_ethernet_row_links_its_shields_driver(self):
        shields = {"w5100": 0, "w5500": 0}
        for row in avr_rows():
            board, flags = row[0], row[2:]
            if not self.is_ethernet(board, flags):
                continue
            # The W5100 shield, unless the row names the other.
            chip = "w5500" if "ETH_CHIP=w5500" in flags else "w5100"
            shields[chip] += 1
            with self.subTest(row=" ".join(row)):
                self.assert_links(row, eth_net(chip, "DHCP=1" in flags))
        # The 2560's plain, optiga and DHCP rows and the Nano's W5100, then the Nano's W5500.
        self.assertGreaterEqual(shields["w5100"], 6)
        self.assertGreaterEqual(shields["w5500"], 1)

    def test_every_avr_row_without_ethernet_links_no_network_driver(self):
        boards = set()
        for row in avr_rows():
            if self.is_ethernet(row[0], row[2:]):
                continue
            boards.add(row[0])
            with self.subTest(row=" ".join(row)):
                self.assert_links(row, SERIAL_NET)
        # The boards whose default is serial too, not only the 2560's ETH=0 rows.
        self.assertLessEqual({"atmega2560", "atmega328p", "atmega32u4", "attiny85"}, boards)

    def test_the_callers_environment_changes_no_row(self):
        with mock.patch.dict(os.environ, {"ETH_CHIP": "w5500", "SOFT_ID": "hmac"}):
            self.assert_links(["atmega2560", "soft"], eth_net("w5100", False))

    def test_a_variable_a_profile_leaves_unset_changes_no_row(self):
        # Each is exported alone, on a row whose profile does not set it, so
        # that no other variable hides it.
        added = "src/net/w5500.c"
        for name, value, board, tier in (
                ("BOARD_SOFT_ID", "hmac", "atmega2560", "soft"),
                ("BOARD_FEATURES_ON", "ALIAS_CERT", "atmega2560", "soft"),
                ("BOARD_REFUSED_TIERS", "soft", "atmega2560", "soft"),
                ("ARCH_BUS_SRCS", added, "atmega2560", "soft"),
                ("ARCH_FW_SRCS", added, "atmega2560", "soft"),
                ("ARCH_OTA_SRCS", added, "atmega2560", "soft"),
                ("BOARD_OTA_GATE_SRCS", added, "atmega2560", "atecc608a"),
                ("OTA_MANIFEST", "1", "atmega328p", "atecc608a"),
                ("BOOT_SECTION", "1", "attiny85", "none")):
            with self.subTest(name=name):
                row = ("firmware-srcs", "BOARD=" + board, "CRYPTO=" + tier)
                want = make(*row)
                self.assertEqual(0, want.returncode, want.stderr)
                with mock.patch.dict(os.environ, {name: value}):
                    got = make(*row)
                self.assertEqual(0, got.returncode, got.stderr)
                self.assertEqual(want.stdout, got.stdout)

    def test_an_exported_board_fact_is_refused(self):
        # Unlike the switches beside them in CALLER_ENV, these five are only a
        # board's or its architecture's, on rows where neither sets the name.
        added = "src/net/w5500.c"
        for name, value, board, tier in (
                ("BOARD_REFUSED_TIERS", "auto", "atmega2560", "soft"),
                ("ARCH_OTA_SRCS", added, "atmega2560", "soft"),
                ("BOARD_OTA_GATE_SRCS", added, "atmega2560", "atecc608a"),
                ("OTA_MANIFEST", "0", "atmega328p", "atecc608a"),
                # The part's flash size, which mk/arch/avr.mk's own check lets through.
                ("BOOT_SECTION", "8192", "attiny85", "none")):
            for flags in ((), ("-e",)):
                with self.subTest(name=name, flags=flags):
                    got = make_exporting({name: value}, "firmware-srcs", "BOARD=" + board,
                                         "CRYPTO=" + tier, *flags)
                    self.assertNotEqual(0, got.returncode, got.stdout)
                    self.assertIn("firmware-srcs: REFUSED. %s came from the environment" % name,
                                  got.stderr)

    def test_a_board_fact_the_profile_sets_is_not_refused(self):
        row = ("firmware-srcs", "BOARD=atmega2560", "CRYPTO=atecc608a", "OTA_STAGE=1")
        want = make(*row)
        got = make_exporting({"OTA_MANIFEST": "0"}, *row)
        self.assertEqual(0, got.returncode, got.stderr)
        self.assertEqual(want.stdout, got.stdout)
        self.assertIn("src/core/ota_manifest.c", got.stdout.split())

    def test_an_exported_board_fact_drops_no_row_of_the_matrix(self):
        # The default board sets BOOT_SECTION; the sub-makes ask boards that do not.
        want = make("firmware-matrix-list")
        got = make_exporting({"BOOT_SECTION": "1"}, "firmware-matrix-list")
        self.assertEqual(0, got.returncode, got.stderr)
        self.assertEqual("", got.stderr)
        self.assertEqual(want.stdout, got.stdout)

    def test_the_command_line_still_sets_the_manifest_switch(self):
        row = ("BOARD=atmega2560", "CRYPTO=atecc608a", "OTA_STAGE=1")
        # Asked directly, and of a sub-make, where the value arrives in MAKEFLAGS.
        sub = "--eval=sub-srcs: ; @$(MAKE) -s --no-print-directory firmware-srcs"
        for goal in (("firmware-srcs",), (sub, "sub-srcs")):
            for value, linked in (("1", "src/core/ota_manifest.c"),
                                  ("0", "src/core/ota_manifest_none.c")):
                with self.subTest(goal=goal[-1], value=value):
                    got = make(*goal, *row, "OTA_MANIFEST=" + value)
                    self.assertEqual(0, got.returncode, got.stderr)
                    self.assertEqual([linked], [src for src in got.stdout.split()
                                                if src.startswith("src/core/ota_manifest")])

    def test_an_added_source_fails_the_comparison(self):
        want = eth_net("w5100", False)
        self.assertEqual(want, listed_sources(want + ["src/main.c"]))
        self.assertNotEqual(want, listed_sources(want + ["src/net/ip.c"]))
        self.assertNotEqual(want, listed_sources(want + ["src/core/tcp_in.c"]))

    def test_a_vendored_source_is_compared_too(self):
        # Names no STACK_WORDS entry matches, in each vendored tree.
        for src in ("src/third_party/tiny/pbuf.c", "third_party/lwip/src/core/pbuf.c",
                    "test/third_party/unity/unity.c"):
            with self.subTest(src=src):
                self.assertEqual(sorted(SERIAL_NET + [src]),
                                 listed_sources(SERIAL_NET + ["src/main.c", src]))


class SoftAliasTest(unittest.TestCase):
    # Issue #283: one soft image links the alias builder, the mps2-an505's, and
    # with the record it keeps that is the version-2 claims set.
    def test_only_the_an505_links_the_alias_builder_on_the_soft_tier(self):
        got = make("firmware-matrix-list")
        self.assertEqual(0, got.returncode, got.stderr)
        links = {}
        for row in (line.split() for line in got.stdout.splitlines()):
            # TFM_NS=1 mints in the secure partition, not in the soft tier.
            if row[1:2] != ["soft"] or "TFM_NS=1" in row:
                continue
            with self.subTest(row=" ".join(row)):
                srcs = make("firmware-srcs", "BOARD=" + row[0], "CRYPTO=soft", *row[2:])
                self.assertEqual(0, srcs.returncode, srcs.stderr)
                links.setdefault("src/caps/alias.c" in srcs.stdout.split(), set()).add(row[0])
        self.assertEqual({"mps2-an505"}, links[True])
        self.assertNotIn("mps2-an505", links[False])
        self.assertIn("atmega2560", links[False])

    def test_the_an505_links_the_record_and_the_version_2_claims_set(self):
        got = make("firmware-srcs", "BOARD=mps2-an505")
        self.assertEqual(0, got.returncode, got.stderr)
        srcs = got.stdout.split()
        for src in ("src/core/hsm_record.c", "src/core/hsm_digest.c", "src/caps/alias.c",
                    "src/caps/alias_tmpl_v2.c", "src/caps/uccs_v2.c", "src/caps/csr.c"):
            self.assertIn(src, srcs)
        self.assertNotIn("src/caps/alias_tmpl_v1.c", srcs)


if __name__ == "__main__":
    unittest.main()
