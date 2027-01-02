### Changed

- **`docs/reference/README.md` is an index** (Refs #1754): one entry per
  document with its version, source, licence and the code that uses it. The
  values taken from a document are cited in that code and on its feature's
  pages.
- **The choice of ATECC608 driver is a decision record** (Refs #1754):
  `docs/dice-attestation/adr-atecc608-driver.md` says why the firmware carries
  its own driver and not Microchip's CryptoAuthLib. It replaces
  `docs/attestation/cryptoauthlib-evaluation.md`.
