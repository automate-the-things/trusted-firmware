### Fixed

- **`make reproducible-check` refuses an empty forwarded `BUILD_DIR`** (#635,
  `scripts/repro_build.py`). `BUILD_DIR=` (or a lone escaped space) made every
  copy build into one absolute `/<board>/...` directory, so it is refused
  before either copy is made.
