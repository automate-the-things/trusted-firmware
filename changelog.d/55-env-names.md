### Fixed

- **make refuses a board fact that comes from the environment** (#55).
  `ARCH_OTA_SRCS`, `BOARD_OTA_GATE_SRCS`, `BOARD_REFUSED_TIERS`,
  `BOOT_SECTION` and `OTA_MANIFEST` belong to a board's `profile.mk` or its
  architecture. On a board that leaves one unset, an exported value changed
  what the image links, with no message; make now stops and names the
  variable. A board's own value no longer reaches the make of another board,
  which dropped rows from `make firmware-matrix-list`. `OTA_MANIFEST=0` and
  `OTA_MANIFEST=1` on the command line work as before.
