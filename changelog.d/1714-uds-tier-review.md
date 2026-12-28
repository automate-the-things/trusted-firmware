### Fixed

- **`tfwprov` refuses a flag given with an empty value** (row
  device-provisioning). `--config ""`, which is what an unset shell variable
  leaves, was read as no `--config`, so a commit went on without the template.
  Every flag given empty, in every mode, now ends the run with an error that
  names it, before the port is opened or a file is written.
- **A secure element's execution error is no longer taken for the eFuse tier.**
  The element's `PROV_INFO` answered `UNSUPPORTED` for it, the status by which
  `tfwprov` knows a part whose UDS is an eFuse key. It now answers `CRYPTO`, and
  `UNSUPPORTED` means that tier only. The other commands answer as before.
- **An ESP32 UDS block that is not both read- and write-protected gives no
  DeviceID point.** After a burn that failed part way, `--commit` and `--verify`
  accepted a block on its key purpose alone. The provisioning image now refuses
  to use such a key, so the operator key is not bound to it either.
