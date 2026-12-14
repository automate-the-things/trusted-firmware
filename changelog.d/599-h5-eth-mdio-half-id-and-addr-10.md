### Added

- **The STM32H5 Ethernet PHY scan is tested with one ID read failing, and the
  boot line at its digit boundaries** (#599). `test/unit/test_h5_eth_mdio.c`
  fails only PHYID2, then only PHYID1, at one address: the scan skips it,
  reports the next PHY, and does not read PHYID2 after PHYID1 failed; and the
  boot line prints address 10 in two digits, address 9 in one, and the hex
  digits 9 and A (`src/hal/cortex-m/stm32h5/hal_eth_mdio.h`). Test only; the
  driver is unchanged.
