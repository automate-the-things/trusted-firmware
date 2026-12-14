### Added

- **The STM32H5 PHY speed decode's reserved codes are tested** (#599).
  `test/unit/test_h5_eth_mac.c` now pins that `tfw_eth_phy_speed` in
  `src/hal/cortex-m/stm32h5/hal_eth_mac.h` returns 0, so the MAC stays stopped,
  for the LAN8742A speed indications 011, 111 and 100, which name no speed, and
  that PSCSR bits outside 4:2 and other BMSR bits do not change a valid answer.
  Test only; the driver is unchanged.
