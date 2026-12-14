### Added

- **The ESP32 tfw-boot flash read's 256-byte bounce is tested** (#599).
  `test/unit/boot/test_boot_hal_esp32_mutate.c` now counts the
  bootloader_flash_read calls a read makes and pins that 255 bytes at an
  aligned address are one call and 255 bytes three past it are two
  (`boot/hal/esp32/boot_hal_esp32.c`). Test only; the boot HAL is unchanged.
