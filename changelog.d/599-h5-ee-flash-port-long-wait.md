### Added

- **The STM32H5 EEPROM flash wait is tested to have no poll bound** (#599).
  `test/unit/test_stm32h5_ee_flash_port.c` holds BSY for 999 polls and hands
  WBNE over to DBNE across 900 polls: the wait ends only on the poll that sees
  the last busy bit clear (`src/hal/cortex-m/stm32h5/ee_flash_port.c`). Test
  only; the port is unchanged.
