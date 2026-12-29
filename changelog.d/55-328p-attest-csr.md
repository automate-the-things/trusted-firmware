### Added

- **The ATmega328P element image answers `ATTEST_CSR` and sets `CAPS` bit 15**
  (Refs #55). The Nano can now sign the possession request ACME finalize
  needs, within its 28 672-byte flash budget and with no growth in static RAM.
  The command follows the alias certificate, so the soft tfwsim, which answers
  as a `CRYPTO=soft` image, still leaves it out. `AUTH_SESSION` stays off on
  the 328P, and the ATmega32U4 and the ATtiny85 stay without the command. No
  Nano has yet run it on hardware.
