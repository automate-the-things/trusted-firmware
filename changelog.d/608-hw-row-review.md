### Fixed

- **`DEVICEID` and `APP_REFERENCE` win over the names they are exported as**
  (#608 slice 9k). A `TFW_HW_DEVICEID` or `TFW_HW_APP_REFERENCE` on the command
  line, or from a parent make, replaced the value given to `make hw-test` and
  `make hw-enroll` without a message.
- **`CRI_DIGEST` reaches `make hw-test` as data** (#608 slice 9k). No shell or
  make expansion runs its text, and a value that is not 64 hex digits is
  refused before the run, as `DEVICEID` is.
- **`make hw-test HW_TFM=1` refuses `PORT=tcp:<addr>`** (#608 slice 9k). The
  enrolment does not dial a board, so it skipped and the run passed without it.
- **The attestation rows check the alias certificate under the pinned DeviceID
  key** (#608 slice 9k). The request rows took the certificate's subject key
  before they checked who signed it, and the Ethernet row checked the
  certificate under its own subject key, which a device with a separate alias
  key fails.
- **The TF-M bench steps and the targets name the same commands** (#608 slice
  9k). `make tfm-image-set` and the help of `make tfm-layout` name `make
  tfm-secure-dev`, the procedure's build, and the board page passes one
  `TFM_WORK=<dir>` to every step, so the set and the write no longer look in
  the default directory.
