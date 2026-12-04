### Fixed

- The ESP32-C3 bootloader links again: `esp_log_timestamp` and `rtc_clk.c`'s IRAM code now
  go last in `iram_loader_seg` (`boot/hal/esp32/bootloader_components/main/layer0.ld`), not
  first. That puts them out of compressed-jump range of every `iram_seg` caller, so ld keeps
  those calls as full `jal`s and a later shrink can no longer leave a `c.j`/`c.jal` out of reach.
  `bootloader_init_spi_flash` and `bootloader_read_bootloader_header` had failed with
  `R_RISCV_RVC_JUMP` truncated, the same failure as #1318 and #1373 (unblocks #599 slice 1).
