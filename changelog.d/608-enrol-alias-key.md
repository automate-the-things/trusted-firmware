### Changed

- **The TF-M partition signs its certification request with the alias key**
  (#608 slice 9g). `ATTEST_CSR` on a `TFM_NS=1` image names the per-boot alias
  key, the subject of the alias certificate, and is signed with it inside the
  partition; it was the DeviceID key. The template, the claims and the 64-byte
  answer do not change, and the DeviceID key now signs two structures there:
  the `ATTEST` frame and the alias certificate. A one-key board does not
  change. `xkms/avr` builds the possession request over the certificate's
  subject key.

### Added

- **go-xkms holds the partition's certification request** (#608 slice 9g).
  `xkms/avr` tests that go-xkms accepts the request for the certificate the
  partition answered, and refuses it for another nonce and for another
  certificate. The QEMU wire run, `make integration-test-tfm-wire`, also
  selects `TestTFMWire/enrol`, with the application reference the host
  derives.
