### Fixed

- The ESP32-C3 HMAC P-256 bootloader links again: layer 0's secure boot v2 refusal line
  (`refused by secure boot v2: signature over 0x... bytes does not verify`) now checks the
  signature with the flash reads, mappings, SHA-256 and
  `esp_secure_boot_verify_sbv2_signature_block` that `esp_image_verify` already links in,
  instead of `esp_image_get_metadata` and `esp_secure_boot_verify_signature`, whose code
  ESP-IDF's bootloader.ld places in `iram_loader_seg` and which overflowed it by 286 bytes
  (#618). The check calls ESP-IDF v5.5's name for it; the first cut called an undeclared
  `esp_secure_boot_verify_sbv2_signature` (#1367).
