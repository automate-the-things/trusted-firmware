### Fixed

- **The ESP32 layer 0 no longer erases flash past a platform partition smaller
  than a sector** (#48). A platform write to a `tfw_plat` partition under 4 KB
  erased and rewrote the whole 4 KB sector, including the flash after the
  partition. Such a partition is now refused with TFW_ERR_RANGE and nothing is
  erased.
