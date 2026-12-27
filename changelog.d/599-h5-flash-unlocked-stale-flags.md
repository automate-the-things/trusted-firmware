### Added

- **The STM32H5 flash driver's stale-flag clear on an unlocked interface is
  tested** (#599). `test/unit/boot/test_boot_stm32h5_flash.c` now starts a
  write on an interface left unlocked with WRPERR, PGSERR and EOP set, and pins
  that no key is written, the three flags are cleared through NSCCR and the
  write lands with TFW_OK (`boot/hal/cortex-m/stm32h5/h5_flash.c`). Test only;
  the driver is unchanged.
