### Changed

- **`tfwprov` says that a commit run again makes a new DeviceID key** (row
  device-provisioning). On a part whose config zone is locked and whose data
  zone is open, `--dry-run`'s note and the first line of `--commit`'s steps now
  say that a new DeviceID key replaces any key an unfinished run made, so a
  point that run printed is no longer the part's. The commands sent, their
  order, the exit codes and the provisioning record are unchanged.
