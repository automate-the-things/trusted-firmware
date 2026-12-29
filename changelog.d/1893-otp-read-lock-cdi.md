### Added

- **tfw-boot's read and lock of the RP2350's device secret** (#1893). DICE
  layer 0 for the part reads the secret from OTP page 60 and then closes the
  page to both security states until the next reset, whatever the read
  answered. Only a complete page gives a CDI and a device seed; a blank, torn
  or otherwise wrong page boots without an identity. The files are tested over
  the OTP model, and no image links them.
