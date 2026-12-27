### Added

- **`make boot-provision-uds` places the soft root's UDS in a release
  `tfw-boot`** (#1714). It takes `BOOT_PUBKEY`, the image-signing public key in
  PEM, draws 32 bytes from the host's random source, puts both into a private
  temporary copy of the release `tfw-boot` and has `boot-flash` write it with
  every check `boot-flash` makes. The copy is deleted on every path, and the
  UDS is never printed or kept. A private key, the bench key's public half and
  a board with no soft-root row in `BOOT_SUPPORTED` are refused. The target
  writes no lock bit: it ends by naming the operator's lock step and
  `make lock-check`, and the part is not provisioned until that passes.
  `boot-flash-uds` keeps its name, its bench image and its development-only
  use, and shares the flash-time patch. `scripts/test_boot_flash_uds.py` runs
  both targets against a stand-in `avrdude`. No wire vector changed.
