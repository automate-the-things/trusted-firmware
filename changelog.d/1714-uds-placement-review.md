### Changed

- **`make boot-provision-uds` needs `BENCH_PUBKEY`** (#1714), the bench key's
  public half in PEM. It refuses a `BOOT_PUBKEY` that is the same key, and stops
  when the file is missing. Before, the comparison ran only on a host that held
  the bench's private key. Make the file on the bench with
  `openssl pkey -in <bench key> -pubout -out <file>`.

### Fixed

- **`make boot-provision-uds` refuses more ways to lose a UDS** (#1714). A
  network programmer in `ISP_PORT` is refused before the UDS is drawn. The guard
  on a locked part reads `LB1` and `LB2` at bits 0 and 1, whatever
  `BOOT_LOCK_PROGRAMMED` a command line gives. The `EESAVE` fuse is read back
  after the write, and the target fails unless it is programmed, also with
  `BOOT_EEPROM_RESTORE=1`.
- **An avrdude verification error no longer prints UDS bytes** (#1714).
  `boot-provision-uds` and `boot-flash-uds` replace the byte values with `0x??`
  and still fail.
- **A file name in `BENCH_KEY` or `TMPDIR` is never read as shell or make
  syntax** (#1714). `BENCH_KEY` reaches the recipes as an environment value, and
  is still one path without spaces. A `TMPDIR` with a space no longer breaks the
  image patch or the write.
- **The provisioning guide names the programmer's port** (#1714) in the
  application write and in the lock write.
