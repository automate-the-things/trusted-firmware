### Fixed

- **The programmer that passed the lock check is the one that writes** (row
  device-provisioning). `make boot-provision-uds` and `make boot-flash-uds` run
  the recipe of `boot-flash` themselves, with every check it makes, and no
  longer start a second make for it. The image it writes has a variable of its
  own, `ARCH_FLASH_IMAGE`, so make's `$<` stays the same through the whole run:
  the lock check, the chip erase and the last read name one programmer and port,
  whatever an `app.mk` reads `ISP_PORT` from. A row that is not in
  `BOOT_SUPPORTED`, a row with two update paths and an AVR profile that does not
  name `EESAVE` are refused before a UDS is drawn, also when the two goals are
  prerequisites of a target of the application. `BOOT_FLASH_ISP`, which named a
  programmer for `boot-flash`, is gone. A variable that an `app.mk` sets for the
  target `boot-flash` alone no longer reaches the other two. A refusal of the
  flash step now names the target that was run.
- **`tfwprov` says of a DeviceID point only what it proves**. A secure element
  whose older firmware answers `UNSUPPORTED` can answer with a point too, and
  `--dry-run`, `--verify` and `--commit` said that such a part holds a UDS. They
  now say that it holds a DeviceID key and name both parts.
- **`tfwprov --write-pubkey` sends Y only after the slot has read back the new
  X**. A `BAD_STATE` or `PROTECTED_REGION` to Y now proves that the slot holds
  the new X beside its old Y. An X that reads back otherwise ends the write:
  `Device.ProvWritePubKey` returns a `*ReadBackError` whose `Want` and `Got` are
  the 32 bytes of X.
