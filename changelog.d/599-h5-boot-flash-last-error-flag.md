### Added

- **The STM32H5 flash writer's last error flag is tested** (#599).
  test_boot_stm32h5_flash now raises OPTCHANGEERR (NSSR bit 23) from an
  operation and leaves it stale before a write, and pins that the first fails
  as internal with the flag cleared through NSCCR and the second clears it and
  lands, so an error mask short of bit 23 fails the suite
  (`boot/hal/cortex-m/stm32h5/h5_flash.c`,
  `src/hal/cortex-m/stm32h5/soc_regs.h`). Test only; the driver is unchanged.
