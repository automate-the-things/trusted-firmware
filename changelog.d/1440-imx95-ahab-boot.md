### Changed

- **FRDM-i.MX95 M7: AHAB alone, no tfw-boot region** (#1440): NXP's ROM, the
  EdgeLock enclave and the System Manager are layer 0 and start the M7 from the
  boot container, so the board's 32 KiB tfw-boot reservation is gone and the
  application links and is measured from ITCM `0x00000000` in the default image
  as in `IMX_BOOT=1`'s. `IMX_BOOT=1` now differs only in leaving the remoteproc
  resource table out, and still takes its own `BUILD_DIR`. `board-check` knows
  a part whose own boot is layer 0 (`boot="soc"`): no `BOOT_*` in `profile.mk`,
  `TFW_BOOT_REGION_SIZE` 0 and the application at the flash base.
