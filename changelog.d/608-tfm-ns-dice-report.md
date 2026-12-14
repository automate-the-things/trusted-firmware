### Added

- **Our non-secure application on TF-M reads the DICE partition** (#608).
  `src/tz/tfm/ns` replaces tf-m-extras' example NS app: it asks the DICE
  partition, through `src/tz/tz_s_client.c`, for the DeviceID point, the
  alias point and the alias certificate for a fixed nonce, and prints them.
  `xkms/cmd/tfw-dice-check` holds that report to go-xkms's `dice.Verify`
  and to the reported DeviceID key's signature; `make tfm-qemu-test` runs it
  on the QEMU mps2-an521 log, `make tfm-dice-host-check` on the host build.
