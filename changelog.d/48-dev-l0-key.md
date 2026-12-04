### Changed

- **ESP32 builds seal with a development-only layer 0 image key by default**
  (#48): `make esp32-build` uses
  `test/testdata/keys/DEVELOPMENT-ONLY-esp32-l0-image-key-p256.pem` when no
  `ESP_IMAGE_KEY` is given, and no longer generates an image key: a named key
  that does not exist stops the build. A production build
  (`ESP_PRODUCTION=1`) compares the SHA-256 of the key's public key with the
  one recorded beside the development key and refuses it on a match.
  `make esp32-qemu-test` reads the key through the same default, and
  `.gitleaks.toml` allows that one file by its full path.
