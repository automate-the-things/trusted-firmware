### Added

- **The STM32H5 tfw-boot flash driver is tested at the bank boundary**
  (#599, `boot/hal/cortex-m/stm32h5/h5_flash.c`). `test_boot_stm32h5_flash`
  now pins that a rewrite at the first byte of bank 2 erases bank 2's sector 0
  through BKSEL and leaves bank 1's sector 0 as it was. Test-only: no firmware
  changes.
