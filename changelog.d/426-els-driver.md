### Added

- **An MCXN947 ELS driver, tested against a register model** (#426).
  `src/hal/cortex-m/mcxn94x/els.c` brings the EdgeLock Secure subsystem up
  and issues one command at a time with a bounded wait: key derivation into a
  slot (CKDF or HKDF), deterministic P-256 key generation that returns the
  public key, signing a digest, and deleting a slot. A command that times out
  or sets the error bit leaves no key: its slot is deleted and its output
  zeroed. Every register offset and bit in `els_regs.h` cites a file pinned in
  `docs/reference/README.md`; what those files do not settle, such as the
  wait's real duration, stays marked not confirmed. The driver has not run on
  a board yet.
