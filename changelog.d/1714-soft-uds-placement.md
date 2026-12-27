### Added

- **`make boot-provision-uds` places the soft root's UDS in a release
  `tfw-boot`** (#1714). It takes `BOOT_PUBKEY`, the image-signing public key in
  PEM, draws 32 bytes from the host's random source, puts both into a private
  temporary copy of the release `tfw-boot` and has `boot-flash` write it with
  every check `boot-flash` makes. The copy is deleted whether the write passes
  or fails, is in memory where the host has a tmpfs at `/dev/shm`, and the UDS
  is never printed or kept. It reads the lock byte first: a part with `LB1` or
  `LB2` programmed, or whose lock byte cannot be read, is left alone. A private
  key, the bench key's public half, a board with no soft-root row in
  `BOOT_SUPPORTED` and a board whose profile names no `LB1` and `LB2` in
  `BOOT_LOCK_PROGRAMMED` (every Cortex-M board) are refused. The target writes
  no lock bit: it ends by naming the operator's lock step and the
  `make lock-check` command for the same programmer, and the part is not
  provisioned until that passes.
  `boot-flash-uds` keeps its name, its bench image and its development-only
  use, and shares the flash-time patch. `scripts/test_boot_flash_uds.py` runs
  both targets against a stand-in `avrdude`. No wire vector changed.
