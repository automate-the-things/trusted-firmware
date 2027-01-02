### Added

- **`scripts/test_board_status.py`** (row `docs-match-main`, #1754): a board
  page or `README.md` that gives a row of `docs/SPEC.md` another status than
  the SPEC's fails `make scripts-test`.

### Fixed

- **Five row statuses read as `docs/SPEC.md` gives them** (row
  `docs-match-main`, #1754): `device-capabilities`, `device-provisioning` and
  `docs-match-main` in `README.md`, `wire-protocol` and `host-sdk` in
  `docs/boards/frdm-imx95-m7.md`.
