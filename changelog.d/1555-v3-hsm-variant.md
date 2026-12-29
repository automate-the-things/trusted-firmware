### Fixed

- **Version 3 images with and without the security-event record have separate names** (row `manifest-device-layers`, #1555): with `ALIAS_UCCS_V3=1` an `HSM=1` image's build directory and release files carry `-hsm`, so building or publishing the `HSM=0` image of the same board and tier no longer replaces it. Images without `ALIAS_UCCS_V3=1` keep their names.
