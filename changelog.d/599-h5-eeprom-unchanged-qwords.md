### Added

- **STM32H5 EEPROM writes are tested to leave unchanged flash alone** (#599).
  `test/unit/test_stm32h5_eeprom.c` rewrites bytes already stored: TFW_OK with
  no erase, no program and no unlock, even with the interface's LOCK stuck; and
  writes a span whose programmed quad-word is unchanged and whose next
  quad-word is blank: programmed in place, no erase
  (`src/hal/cortex-m/stm32h5/hal_eeprom.c`, `ee_flash.c`, over
  `boot/hal/cortex-m/stm32h5/h5_flash.c`). Test only; the drivers are
  unchanged.
