### Fixed

- **The ESP32-C3 layer 0 bootloader links again** (#1392). Calls from the
  ESP-IDF objects at the top of iram_seg into iram_loader_seg were relaxed
  to compressed jumps that no longer reached once the code in front of them
  shrank (R_RISCV_RVC_JUMP truncated against `esp_log_timestamp` and
  `rtc_clk_apb_freq_update`). Those objects are now compiled with
  `-mno-relax` from the bootloader's main component, whatever layer 0's
  size, and `layer0.ld`, which reordered iram_loader_seg and drew two
  memory-region warnings, is gone.
