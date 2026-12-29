### Changed

- **`tfwprov` provisions a part whose UDS is an eFuse key** (row
  device-provisioning). `--dry-run`, `--commit` and `--verify` used to stop on
  the ESP32's `hmac-p256` tier, which answers `UNSUPPORTED` to the first read.
  That answer now selects the tier's own steps: the commit burns the UDS once,
  prints the DeviceID point and joins it to the `--record` file, and a part that
  already holds a UDS is refused before the burn. The first line of the output
  names the tier on every part. `--config` is checked after the first read:
  required on a secure-element part, as before, and refused on an eFuse-UDS
  part, which has no config zone. So a missing `--config` is now reported once
  the port is open. No flag is added, and the exit codes and the commands sent
  to a secure element are unchanged.
