### Changed

- **On ESP32, OTA_CONFIRM's signature is now checked: the application writes it to a confirm request in tfw_auth, and layer 0 verifies it with the image key at the next reset and marks the image valid; an unverified confirm rolls back** (#618, owner q316 b). OTA_ACTIVATE erases any confirm request an earlier trial left, so it never confirms a later trial. Tests: test_boot_l0_esp32, test_boot_l0_esp32_mutate, test_boot_hal_esp32_mutate, test_esp_ota.
