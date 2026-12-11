### Added

- **The Mega's soft-root Ethernet identity, kept across a reset under simavr**
  (Refs #55). `make integration-test-boot` gains the `net-identity` mode: the
  ATmega2560's soft-root image (`ETH=1`, W5100, `CRYPTO=soft`) is asked over
  TCP for its whole 164-byte evidence (ATTEST with a nonce, then pages 1 to
  3) before and after a reset that keeps flash and EEPROM. Both verify under
  the DeviceID P-256 key the harness derives from the UDS with the firmware's
  own derivation, carry AlgID 0x11, the nonce asked and the provisioned
  serial; the same image under another UDS signs evidence that key refuses.
  The soft tier links no alias certificate or ATTEST_CSR, so neither is read.
  A simulator rehearsal of item 7, not the board proof.
