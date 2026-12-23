### Fixed

- **`scripts/efuse_summary.py` no longer prints the classic ESP32's key
  blocks** (Refs #1482). The classic ESP32 names its flash-encryption,
  secure-boot and user key blocks `BLOCK1`, `BLOCK2` and `BLOCK3`; `parse`
  and `diff` now report those fields by name only, as they already did for
  MAC, chip id, unique id, key and digest fields. The match is on the whole
  name, so `BLOCK0` and the other fields are still shown.
