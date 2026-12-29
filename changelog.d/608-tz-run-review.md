### Fixed

- **The `TZ=1` size check and QEMU run refuse what they cannot read** (#608):
  `tz-size-check` fails when `nm` fails or a size symbol is missing, where the
  non-secure image could pass on the secure image's values. `qemu_tz_test.sh`
  waits for the whole SecureFault line, so a loaded runner does not fail a
  correct image, and it sees an unexpected `fault` line that ends with CRLF.
