### Fixed

- **`make boot-provision-uds` writes with the programmer that read the lock
  byte** (#1714). An application's `app.mk` can give `boot-flash` its own
  `ISP_PORT` or `ISP_PROG`; the chip erase could then reach another board,
  which nothing had checked. That value no longer changes this write.
- **`BOOT_EESAVE_FUSE` and `BOOT_EESAVE_BIT` come from the board's profile
  alone** (#1714). make refuses either one on the command line, whatever the
  target, and an `app.mk` cannot change them for one target. Another bit could
  pass for `EESAVE`, and the chip erase would then take the EEPROM.
- **make no longer expands `BENCH_KEY`, `BENCH_PUBKEY` and `TMPDIR`** (#1714).
  A `$(...)` in one of them is part of the name and runs nothing. One given on
  the command line alone still reaches the recipes.
- **`tfwprov` refuses an empty string flag also when a later one has a value**
  (#1714). Before, `--out "" --out <file>` passed.
- **The provisioning guide says how to choose between two programmers** (#1714),
  before the factory record, and names the port in every ISP command: attach
  one matching programmer, or name the port with its serial number.
  `ISP_PORT=usb` does not choose one.
