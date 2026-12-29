### Added

- **A second signature in the update manifest** (#1807, slice 2). The manifest
  reader has a signature class, one file per image. The classical class reads
  one ES256 block, as before. The hybrid class (`src/core/suit_sig_hybrid.c`)
  reads that block and then one HSS/LMS block over the same digest, and refuses
  a manifest that lacks either, holds a third or swaps them. No board selects
  it yet, and a classical image does not grow.

### Changed

- **SDK:** `ImageEnvelopeMax` is 2176, the longest envelope any board reads, so
  `ParseImage` accepts a hybrid manifest. A classical board still refuses an
  envelope over 320 bytes.
