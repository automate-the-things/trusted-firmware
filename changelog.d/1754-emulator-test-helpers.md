### Changed

- **The emulator tests share one copy of their helpers** (#1754): the wire
  framing and the marker run of the simavr harnesses, the whole-image SHA-256
  of the Cortex-M signer, the QMP client, and the shell that stops QEMU.

### Fixed

- **`cm_image` names the symbol listing that lacks a slot** (#1754), not only
  the slot.
