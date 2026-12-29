### Changed

- **`make hw-test HW_TFM=1` selects the rows a TF-M image answers** (#608
  slice 9j). With no `HW_TEST_RUN` it ran the board's default list, which is
  the soft tier's. It now runs the CAPS and identity rows, and the two rows
  that check a digest when `CRI_DIGEST` is given. `HW_TEST_RUN` still names
  others, and a run without `HW_TFM` does not change. A board with no TF-M
  image is refused before the first run.
- **The threat model says where the three-structure limit holds** (#608 slice
  9j). It is the serial interface's. The TF-M partition also signs a
  non-secure caller's digest with the alias key, never with the DeviceID key;
  the page names what the partition checks and what the verifier checks.

### Fixed

- **`DEVICEID` reaches `make hw-test` and `make hw-enroll` as data** (#608
  slice 9j). No shell or make expansion runs its text, and a value that is not
  128 hex digits is refused before the run, as `APP_REFERENCE` is.
- **The STM32H573I-DK bench procedure builds the development image** (#608
  slice 9j). It named `make tfm-secure`, but the DeviceID key it gives is
  `make tfm-secure-dev`'s.
- **The Ethernet CSR row checks the certificate's subject key** (#608 slice
  9j), as the serial rows do, and not the DeviceID key.
