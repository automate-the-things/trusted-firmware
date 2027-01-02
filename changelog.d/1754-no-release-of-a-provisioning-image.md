### Fixed

- `make provenance-one` and `make sbom-one` refuse `PROVISION=1`, because a
  provisioning image is not for release (Refs #1754).
- **A firmware-matrix row has one `PROVISION`** (Refs #1754).
  `scripts/prov-absent-check.py` refuses a row that assigns `PROVISION` twice,
  or with a value other than 0 or 1. make takes the last of two assignments, so
  a row with `PROVISION=1 PROVISION=0` was a production image checked as a
  provisioning one. A row that says `PROVISION=0` is asked as it stands.
- The version 3 round under simavr compares the `eat_nonce` claim with the
  round's nonce, which it looked for anywhere in the claims set before.
