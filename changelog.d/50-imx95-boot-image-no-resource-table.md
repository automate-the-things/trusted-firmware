### Changed

- **The i.MX 95 boot-container image links no resource table** (#50). The
  `IMX_BOOT=1` build of `frdm-imx95-m7` leaves `rsc_table.c` out through the
  board's `BOARD_HAL_OPTIONAL`, so its `.resource_table` is empty. Remoteproc is
  development-only, and outside development the M7 is closed to the A55. The
  default build is the development image that Linux's remoteproc loads, and it
  keeps its table. No C changed. Closing the M7 to the A55 (H2) is the System
  Manager's configuration in trusted-imx95.
