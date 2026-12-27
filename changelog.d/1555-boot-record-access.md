### Added

- **The check for what MCUboot measured under TF-M** (row
  `manifest-device-layers`). At the pinned TF-M, a partition outside its tree
  is refused the boot data itself and may read the measurements from TF-M's
  Measured Boot service. `src/tz/tfm/dice_boot_record.c` takes one answer of
  that service and gives the secure or the non-secure image's value, and
  refuses an answer that names another component or none, or is not 32 bytes.
  No image links it yet: the DICE partition's development build still signs a
  fixed firmware measurement.
  `docs/manifest-device-layers/engineering.md` has what the build needs.
