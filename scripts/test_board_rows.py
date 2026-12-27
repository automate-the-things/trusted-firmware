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

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def make(*args):
    # Not the parent make's flags: a CRYPTO= on `make scripts-test` would
    # otherwise reach these as a command-line variable.
    env = {k: v for k, v in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL")}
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
        # The element tier, and the same with Ethernet on either shield (#55 Q1, owner rulings of 2026-10-17).
        self.assertEqual([["atmega328p", "atecc608a"],
                          ["atmega328p", "atecc608a", "ETH=1"],
                          ["atmega328p", "atecc608a", "ETH=1", "ETH_CHIP=w5500"]], nano)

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


def network_sources(srcs):
    return sorted(s for s in srcs
                  if s.startswith(("src/net/", "src/proto/"))
                  or any(w in os.path.basename(s).lower() for w in STACK_WORDS))


def avr_rows():
    got = make("firmware-matrix-list")
    if got.returncode != 0:
        raise AssertionError(got.stderr)
    rows = [line.split() for line in got.stdout.splitlines()]
    return [r for r in rows if r and r[0].startswith(("atmega", "attiny"))]


class NetworkSourcesTest(unittest.TestCase):
    # Issue #55: the "no IP stack" requirement, pinned on what each row links.
    # The ATmega2560 defaults to ETH=1, so its rows without ETH= are Ethernet rows.
    ETH_DEFAULT = {"atmega2560": True}

    def test_every_avr_ethernet_row_links_the_listed_network_sources(self):
        eth_rows = 0
        for row in avr_rows():
            board, tier, flags = row[0], row[1], row[2:]
            eth = "ETH=1" in flags or ("ETH=0" not in flags and self.ETH_DEFAULT.get(board, False))
            if not eth:
                continue
            eth_rows += 1
            with self.subTest(row=" ".join(row)):
                got = make("firmware-srcs", "BOARD=" + board, "CRYPTO=" + tier, *flags)
                self.assertEqual(0, got.returncode, got.stderr)
                chip = make("board-eth-chip", "BOARD=" + board, *flags)
                self.assertEqual(0, chip.returncode, chip.stderr)
                want = eth_net(chip.stdout.strip(), "DHCP=1" in flags)
                self.assertEqual(want, network_sources(got.stdout.split()))
        # The 2560's plain, optiga and DHCP rows, and the Nano's two shields.
        self.assertGreaterEqual(eth_rows, 7)

    def test_the_serial_rows_link_no_network_driver(self):
        for row in avr_rows():
            board, tier, flags = row[0], row[1], row[2:]
            if "ETH=0" not in flags or "ETH=1" in flags:
                continue
            with self.subTest(row=" ".join(row)):
                got = make("firmware-srcs", "BOARD=" + board, "CRYPTO=" + tier, *flags)
                self.assertEqual(0, got.returncode, got.stderr)
                self.assertEqual(SERIAL_NET, network_sources(got.stdout.split()))

    def test_an_added_source_fails_the_comparison(self):
        srcs = eth_net("w5100", False) + ["src/main.c", "src/third_party/lwip/tcp_in.c"]
        self.assertNotEqual(eth_net("w5100", False), network_sources(srcs))
        self.assertNotEqual(eth_net("w5100", False),
                            network_sources(eth_net("w5100", False) + ["src/net/ip.c"]))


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
