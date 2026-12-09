### Added

- **The STM32H5 EEPROM flash port's wait is tested across a busy hand-over**
  (#599). `test/unit/test_stm32h5_ee_flash_port.c` lets BSY rise again as
  WBNE drains, and DBNE rise as WBNE clears: the wait keeps polling until one
  reading has BSY, WBNE and DBNE all clear, not until each has been seen clear
  once (`src/hal/cortex-m/stm32h5/ee_flash_port.c`). Test only; the driver is
  unchanged.
