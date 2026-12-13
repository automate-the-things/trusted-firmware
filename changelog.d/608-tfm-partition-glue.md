### Added

- **The DICE partition builds into TF-M** (#608). `src/tz/tfm/tfw_dice_partition.c`
  is its SFN side: at init it derives the UDS from the hardware unique key
  (HKDF-SHA256, info `tfw-dice-uds-v1`) and reads the non-secure image's
  measurement from Measured Boot slot 3, refused unless locked and SHA-256;
  a refusal leaves the service answering `TFW_ERR_NOT_PROVISIONED`.
  `src/tz/tfm/CMakeLists.txt` and `scripts/tfm-build.sh` build it, with
  tf-m-extras' Measured Boot partition, into the secure image.
  `test_dice_partition_tfm` tests it on host.
