### Changed

- **FRDM-IMX95 M7: AHAB alone, the application at the ITCM base** (row
  `imx95`, #1440 slice 8). The boot container's AHAB verifies the M7 image and
  the System Manager starts it from ITCM `0x00000000`, so the board reserves no
  tfw-boot region: `BOOT_SECTION`, `BOOT_BASE` and `BOOT_BUDGET` leave
  `profile.mk`, `TFW_BOOT_REGION_SIZE` is 0 in `board_profile.h`, and
  board-check's `mimx9596-m7` has no `boot_end`. Every build now links and
  measures the application from ITCM `0x00000000` (it was the `0x00008000`
  slot unless `IMX_BOOT=1`). The remoteproc resource table stays in the
  default, development image; `IMX_BOOT=1` still leaves it out. `make lint`'s cppcheck run for
  the board leaves the boot HAL out (`LINT_NO_BOOT_BOARDS` in `mk/host.mk`):
  no tfw-boot is built under its header.
