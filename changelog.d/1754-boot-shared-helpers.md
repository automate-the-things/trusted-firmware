### Changed

- **`tfw-boot` keeps one copy of three helpers** (#1754). The little-endian
  32-bit read and write are `boot/boot_le.h`'s, for the handoff block, the boot
  session, the platform block and both sides of the staged image. The P-256
  image key is declared once, in `boot/verify/p256_key.h`, and read by one load
  that refuses an erased slot. A row without OTA in boot takes its no-op
  `tfw_boot_session_open` from `boot/recovery/session_none.c`. Behaviour is
  unchanged.
