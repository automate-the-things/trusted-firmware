### Changed

- **The ESP32 host tests share one copy of each ESP-IDF stand-in header, and
  the Cortex-M register models one table** (#1754). `esp_err.h`, `esp_log.h`,
  `esp_random.h`, `esp_hmac.h` and `driver/ledc.h` stand once, in
  `test/mock/esp32/`; `SOC_LEDC_SUPPORT_HS_MODE` gives a suite the original
  ESP32's two LEDC speed modes. `rp2350_model.c` keeps its registers in
  `regfile_model.c`.
