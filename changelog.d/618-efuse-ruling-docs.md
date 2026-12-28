### Changed

- **The ESP32 documents cite owner ruling 1881 for the eFuse floor** (row
  `ota`, #618). `docs/ota/api.md` ("ESP32", Anti-rollback),
  `docs/ota/engineering.md` row 46, the OTA ADR's ESP32-P4 floor line,
  `docs/multi-arch/esp32-p4-design.md` and
  `docs/multi-arch/adr-esp-idf-integration.md` no longer call the eFuse
  release policy open: no board's eFuse floor advances before the first v1
  production release candidate, after a fuse simulation tier. Documentation
  only.
