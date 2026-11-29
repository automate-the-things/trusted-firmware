### Added

- **The STM32H5 EEPROM write is tested against the flash status flags** (#599).
  `test/unit/test_stm32h5_eeprom.c` leaves a write-protect error set in the
  flash status register before a write: the write still lands and the flag is
  cleared; and a finished write leaves no end-of-operation flag set
  (`boot/hal/cortex-m/stm32h5/h5_flash.c` under
  `src/hal/cortex-m/stm32h5/hal_eeprom.c`). Test only; the driver is unchanged.
