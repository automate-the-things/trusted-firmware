### Added

- **The ESP32 HMAC/P-256 tier's refused-scalar signing path is tested** (#599).
  `test/unit/test_esp_hmac_p256_mutate.c` now has micro-ecc refuse the
  DeviceID scalar at signing, and pins a crypto error with no algorithm id, a
  zeroed signature and the seed wiped where the peripheral wrote it
  (`src/hal/esp32/crypto_hmac_p256.c`). Test only; the tier is unchanged.
