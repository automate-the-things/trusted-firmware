### Added

- **The Mega's soft-root Ethernet identity, kept across a reset under simavr**
  (Refs #55). `make integration-test-boot` gains the `net-identity` mode: the
  ATmega2560's soft-root image (`ETH=1`, W5100, `CRYPTO=soft`) is read over
  TCP for its alias certificate, its evidence's DeviceID and its CSR
  signature before and after a reset that keeps flash and EEPROM; all three
  are byte-identical, an ATTEST with a fresh nonce carries that nonce, and
  the same image on another UDS answers another DeviceID. A simulator
  rehearsal of item 7, not the board proof.
