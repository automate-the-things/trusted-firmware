### Changed

- **The firmware SBOM names the local patches of a vendored tree** (Refs #1675)
  and refers to the tree's pin file by its SHA-256. The C library is the
  installed package that owns the `libc.a` the compiler links; another package,
  or one that is not installed, fails `make sbom`.

### Fixed

- `make sbom` fails when the tiers of a board cannot be read (Refs #1675). It
  left that board out and passed.
- `make sbom-go` runs the Go command that `GO` names (Refs #1675), not the first
  `go` of `PATH`.
