### Fixed

- **`make boot-provision-uds` checks the programmer again where it writes**
  (#1714). An application's `app.mk` can give `boot-flash` its own `ISP_PORT`;
  a network programmer named there is now refused before the write.
- **`BOOT_EESAVE_FUSE` and `BOOT_EESAVE_BIT` come from the board's profile
  alone** (#1714). `boot-flash`, `boot-flash-uds`, `boot-provision-uds` and
  `board-restore` refuse either one on the command line, and an `app.mk` cannot
  change them for one target. Another bit could pass for `EESAVE`, and the chip
  erase would then take the EEPROM.
- **make no longer expands `BENCH_KEY`, `BENCH_PUBKEY` and `TMPDIR`** (#1714).
  A `$(...)` in one of them is part of the name and runs nothing.
- **`tfwprov` refuses an empty string flag also when a later one has a value**
  (#1714). Before, `--out "" --out <file>` passed.
- **The provisioning guide says how to choose between two programmers** (#1714):
  attach one matching programmer, or name the port with its serial number.
  `ISP_PORT=usb` does not choose one.
