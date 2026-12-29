### Added

- **`make licence-check` holds the licence of every dependency to
  `docs/licence-allowlist`** (Refs #1675): the modules of the Go SBOMs, the
  vendored trees, and the tools, packages and components this repository pins.
  It prints one line for each that is off the list. No stage runs it.

### Changed

- **The firmware SBOM names the local patches of a vendored tree** (Refs #1675)
  and refers to the tree's pin file by its SHA-256. The C library is the
  installed package that owns the `libc.a` the compiler links; another package,
  or one that is not installed, fails `make sbom`. The SBOMs give the licence of
  the C library, of the Go standard library and of the project's own Go modules.

### Fixed

- `make sbom` fails when the tiers of a board cannot be read (Refs #1675). It
  left that board out and passed.
- `make sbom-go` runs the Go command that `GO` names (Refs #1675), not the first
  `go` of `PATH`.
