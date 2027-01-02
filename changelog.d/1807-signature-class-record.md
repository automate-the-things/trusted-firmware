### Added

- **A record of each signature's class beside a sealed image** (#1807,
  slice 4). `make image-seal` writes `<image>.signatures.json` beside the
  stream: for the trailer's signature and the manifest's, what it covers, its
  algorithm, and its class, `classical` or `hybrid`. It is read from the stream
  itself by the new verb `image-seal classes`, and a stream that does not parse
  leaves no record. `suit-emit class` prints the class a board's manifest takes.

### Fixed

- **`make suit-envelope` takes a signature file with a space in its name**
  (#1807). `SUIT_SIG` and `SUIT_SIG_PQ` were split at the space.
- **`suit-emit tbs` removes no file it is given** (#1807). On a board with one
  signature it refuses a second output file; `make suit-tbs` removes the
  `.suit-tbs-pq` of an earlier hybrid build.
- **The longest hybrid envelope counts the longest component identifier**
  (#1807). The bound is computed from the reader's own limits: 2157 bytes, still
  within the 2176 a hybrid board reads.
- **Two runs of the development signer no longer share a temporary file**
  (#1807). `scripts/dev_hsslms.py` writes through a file of its own.
- **`make bench-sign` signs the manifest's ES256 bytes** (#1807). It signs each
  of `.tbs`, `.suit-tbs` and `.suit-tbs-pq` that is there, and refuses when none
  is.
