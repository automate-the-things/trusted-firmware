### Added

- **The build writes a manifest with two signatures** (#1807, slice 3). For a
  hybrid board `make suit-tbs` writes a second file to sign, `.suit-tbs-pq`,
  and `make suit-envelope` takes its signature as `SUIT_SIG_PQ=<file>` beside
  `SUIT_SIG`. It stops and names the one that is missing. For every other board
  the files are what they were, and a `SUIT_SIG_PQ` is refused. No board is
  hybrid yet.
- **A longer second signature cannot outgrow the envelope's buffers.** The
  build fails when the longest manifest a hybrid board reads no longer fits
  `TFW_SUIT_ENVELOPE_LIMIT`.
