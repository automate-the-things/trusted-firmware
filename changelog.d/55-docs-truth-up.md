### Fixed

- **The Ethernet transport's documentation matches main** (#55): the
  allow-list is named where it lives, the table `tfw_link_eth_allows` in
  `src/proto/link_eth.h` (shared with the STM32H5's Ethernet wire), in
  `docs/ethernet-transport/engineering.md`'s requirement table, Files and
  Invariants, re-audited on main 6b9f45ae with no status moved. The Nano's
  matrix row gives the measured 21 612 / 16 384 bytes of flash and
  1 121 / 1 024 of RAM with `ETH=1`, and the bench network in
  `test-matrix.md` and `docs/development/hardware-enrollment.md` is the
  development network, VLAN 101 (owner ruling 627).
