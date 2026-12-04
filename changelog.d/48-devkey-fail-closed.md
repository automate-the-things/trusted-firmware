### Security

- **A production ESP32 build fails closed when the development key's digest
  is missing** (#1403, #48): with `ESP_PRODUCTION=1`, `make esp32-build`
  refuses every image key when
  `test/testdata/keys/DEVELOPMENT-ONLY-esp32-l0-image-key-p256.pub.sha256` is
  missing or empty, where it used to take the development key. The image
  key's path reaches the shell quoted, so a path with a single quote in it is
  read and judged like any other.
