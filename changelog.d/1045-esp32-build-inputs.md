### Fixed

- **The ESP32 build runs for every file it reads** (#1045). A change to
  `VERSION`, the development image key, `scripts/ref_coswid.py`,
  `scripts/app_symbols.py` or `scripts/docker-tag.sh` alone started no ESP32
  build, neither on a pull request nor in the merge queue. All five are now in
  both path sets of `ci.yml`.
