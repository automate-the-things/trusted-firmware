### Fixed

- **The programmer that passed the lock check is the one that writes** (row
  device-provisioning). `make boot-provision-uds` and `make boot-flash-uds` run
  the recipe of `boot-flash` themselves, with every check it makes, and no
  longer start a second make for it. No line of an `app.mk` changes the
  programmer after the lock byte was read, and `BOOT_FLASH_ISP`, which named one
  for `boot-flash`, is gone. A variable that an `app.mk` sets for the target
  `boot-flash` alone no longer reaches the other two. A refusal of the flash
  step now names the target that was run.
- **`tfwprov` says of a DeviceID point only what it proves**. A secure element
  whose older firmware answers `UNSUPPORTED` can answer with a point too, and
  `--dry-run`, `--verify` and `--commit` said that such a part holds a UDS. They
  now say that it holds a DeviceID key and name both parts.
- **`tfwprov --write-pubkey` sends Y only after the slot has read back the new
  X**. A `BAD_STATE` or `PROTECTED_REGION` to Y now proves that the slot holds
  the new X beside its old Y. An X that reads back otherwise ends the write:
  `Device.ProvWritePubKey` returns a `*ReadBackError` whose `Want` and `Got` are
  the 32 bytes of X.
