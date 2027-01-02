### Added

- **The write of the RP2350's device secret into its OTP page** (#1893).
  `rp_otp_provision` draws the secret from the part's own generator, closes
  the page to the Non-secure and bootloader states before it writes, reads the
  page back and makes it read-only to the Secure state. A page that is not
  blank is never written, and after a power loss at any bit the page is blank,
  whole or refused. The sequence is tested over models of the OTP and of the
  generator, and no image links it.
