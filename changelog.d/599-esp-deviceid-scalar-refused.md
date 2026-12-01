### Added

- **The ESP32 DeviceID's refused-scalar path is tested** (#599).
  `test/unit/test_esp_hmac_p256_mutate.c` now has its RNG stand-in give only
  zeros, so micro-ecc refuses the UDS-seeded scalar, and pins that the part
  then has no DeviceID, logs the refusal once and zeroes the seed
  (`src/hal/esp32/crypto_hmac_p256.c`). Test only; the provider is unchanged.
