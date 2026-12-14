### Added

- **The STM32H5 flash wait is tested to leave the status flags and the mask to
  its caller** (#599). `test/unit/test_stm32h5_ee_flash_port.c` holds the wait
  on BSY with EOP and every error flag set: they are all still set when it
  returns; and holds it on WBNE inside a caller's mask: the mask stays on and
  the wait takes no save, restore or barrier of its own
  (`src/hal/cortex-m/stm32h5/ee_flash_port.c`). Test only; the port is
  unchanged.
