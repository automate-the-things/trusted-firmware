### Fixed

- **The classic ESP32's secure-boot bootloader fits the ROM's 48 KB staging area again** (row 618): with the confirm-record check in layer 0 the signed bootloader had grown to 56 KB and the ROM refused it. `boards/esp32-qemu/sdkconfig.defaults.esp32` compiles ESP-IDF's own bootloader messages out on the ESP32 only (`CONFIG_BOOTLOADER_LOG_LEVEL_NONE`), and `boot/hal/esp32/boot_l0.c` keeps layer 0's error and info lines with its own `LOG_LOCAL_LEVEL`, so the signed bootloader is 40 KB; the C3's bootloader is unchanged.
