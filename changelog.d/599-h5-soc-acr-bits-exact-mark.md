### Added

- **The STM32H5 SoC bring-up's FLASH_ACR bits and reset-request mark are
  tested exactly** (#599). `test/unit/test_stm32h5_soc.c` runs the early hook
  over a FLASH_ACR with prefetch and write delay set and sees only the latency
  change, and reads a SYSRESETREQ behind a mark one bit off the request mark
  as unknown, not software (`src/hal/cortex-m/stm32h5/hal_soc.c`). Test only;
  the driver is unchanged.
