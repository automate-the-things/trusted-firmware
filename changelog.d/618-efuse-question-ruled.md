### Changed

- **The ESP32-P4 eFuse floor question is answered** (row `ota`, #618). Under
  owner ruling 1881 no board's eFuse floor advances before the first v1
  production release candidate, after a fuse simulation tier.
  `docs/ota/README.md` question 9, `docs/ota/engineering.md` remaining slice
  11 and the row plan (`docs/plans/618.md`, slice 7) say so; until then the
  floor is the software record in `tfw_floor`.
