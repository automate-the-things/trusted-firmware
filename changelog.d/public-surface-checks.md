### Fixed

- **The public-surface checks no longer miss a row or a signature** (#1547).
  `public_surfaces_check.py` now requires each row of
  docs/public-surfaces.md by its whole name, the ATTEST response, the DICE
  PSA token and each EEPROM row among them, so deleting any one row fails.
  A new test of sdk/go, `api_surface_test.go`, compares the exported API of
  every public package (signatures, struct fields, interface methods,
  constant and variable types) with the listing in `sdk/go/testdata/api/`,
  naming each symbol that changed; `-update-api` rewrites the listing.
