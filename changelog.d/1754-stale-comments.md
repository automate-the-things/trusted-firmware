### Fixed

- **`make hw-test BOARD=esp32p4-poe` selects the rows of the tier the board
  has** (#1754). The row list described a `CRYPTO=none` image, and the board
  builds `hmac-p256` with the operator session on. Its run now has the blank
  element's refusal and leaves out the refusals of a session and an
  `ATTEST_CSR` that the image has. The rows that need a UDS in eFuse are held
  under #48, and `OTA_INFO` under #640.
