### Added

- **The FRDM-MCXN947 page documents EdgeLock from a pinned source** (#426).
  `docs/reference/README.md` pins the MCUXpresso SDK's ELS/PKC files and the
  PUF v3 header by commit and SHA-256, and the board page's new EdgeLock
  section cites them by line: the ELS commands the DICE layer-0 row will use
  (key derivation into a slot, deterministic P-256 key generation, signing a
  digest, deleting a slot, SHA-256 hashing), key-slot properties, status and
  error bits, and the PUF's role. What only the reference manual settles is
  marked not confirmed and listed in the row plan's Q1. Docs only; no board
  code changes.
