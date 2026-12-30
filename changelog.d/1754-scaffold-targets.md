### Added

- **The scaffold's target names** (#1754). `make all`, `fmt`, `vet`, `gosec`,
  `bench` and `coverage-report` run the existing build, Go, benchmark and
  coverage work, and `make help` lists them.

### Fixed

- **A reference CoSWID names each layer once** (#1754).
  `scripts/ref_coswid.py` refuses a layer name given twice, which it wrote as
  two entries with one name.
