### Fixed

- **The ESP32-C3 bootloader links again** (row `ota`, #618). Layer 0's
  OTA_CONFIRM record check (#1318) grew the bootloader until ESP-IDF's
  `rtc_clk_init` could no longer reach `rtc_clk_apb_freq_update` with the
  compressed jump the linker relaxes its call to, and the esp32c3 QEMU builds
  failed to link. A small linker script beside layer 0 now places `rtc_clk.c`'s
  IRAM functions first in the loader's IRAM region, right after the region
  `rtc_clk_init` is in, on the C3 only. Layer 0's checks are unchanged.
