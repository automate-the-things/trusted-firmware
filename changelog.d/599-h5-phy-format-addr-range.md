### Fixed

- **The STM32H5 PHY boot line prints only a clause 22 address** (#599).
  `tfw_phy_format` in `src/hal/cortex-m/stm32h5/hal_eth_mdio.h` printed any
  address it was given, so 32-99 printed a number no MDIO bus has and 100 or
  more printed a non-digit (255 printed `addr=I5`); it now returns 0 and writes
  nothing for an address past 31. The probe only finds 0-31, so every boot line
  is unchanged. Tested in `test/unit/test_h5_eth_mdio.c`.
