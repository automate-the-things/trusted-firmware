### Added

- **`make esp32-build` takes `ALIAS_UCCS_V3=1` on the `hmac-p256` tier** (row
  `manifest-device-layers`, #1555 slice 7). The image's claims set names `"fw"`
  and, with an application, `"app"`, and the build writes the reference CoSWID
  beside the sealed image with `"fw"` the digest layer 0 measures. The tag-id
  covers ESP-IDF's inputs and the sdkconfig. `wirecheck -reference` holds a
  device's `ATTEST_CERT` to that reference, and `make esp32-qemu-test` runs it.
