### Added

- **The ESP32 layer 0 has a software anti-rollback floor**: a two-copy, CRC-checked floor record (a lost floor, every copy torn, fails closed and is never read as a fresh device's 0), the image's security version checked against it, raised only when a trial is confirmed, and a fuse-backed floor only behind `TFW_L0_FUSE_FLOOR` (off by default); not yet wired into the boot path (#52, owner ruling 316 b). Tests: test_boot_l0_floor, test_boot_l0_floor_fuse.
- **Only a fully erased ESP32 floor record is a fresh device**: a record that is not all 0xFF and does not parse (a damaged magic byte among them) is damaged, so with no valid copy beside it the floor load fails closed (#52).
