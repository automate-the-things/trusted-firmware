### Added

- **The STM32H5 flash writer's error precedence is tested** (#599).
  test_boot_stm32h5_flash now raises WRPERR and PGSERR from one operation, and
  pins that the update is a protected region, not internal, with both flags
  cleared through NSCCR in one write (`boot/hal/cortex-m/stm32h5/h5_flash.c`).
  Test only; the driver is unchanged.
