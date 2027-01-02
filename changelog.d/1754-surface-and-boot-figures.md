### Changed

- **`-update-api` refuses a removal** (row `public-surface-stability`, #1754):
  an update of the Go SDK's or the xkms adapter's API listing that drops or
  changes a listed symbol names it and writes nothing, unless
  `-allow-api-removal` is passed too.
- **The soft base row's boot time is held** (row `secure-boot`, #1754): the
  simavr run fails when the first byte comes later than the documented 303 s
  and half again.
- **`make integration-test-boot-upgrade` names its hop** (#1754): each recorded
  release image goes to this build's image in one, and the run ends with the
  number of images it took.
