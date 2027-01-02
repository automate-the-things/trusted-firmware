### Added

- **`scripts/test_board_status.py`** (row `docs-match-main`, #1754): a board
  page or `README.md` that gives a row of `docs/SPEC.md` another status than
  the SPEC's fails `make scripts-test`.

### Fixed

- **The RP2350 flash write reads back** (row `rp2350`, #1754): a sector that
  does not read as it was written is `TFW_ERR_INTERNAL`, as on the
  STM32H5 and the MCXN947, so `tfw-boot` no longer takes a lost platform-block or image
  write for a good one.
- **Five row statuses read as `docs/SPEC.md` gives them** (row
  `docs-match-main`, #1754): `device-capabilities`, `device-provisioning` and
  `docs-match-main` in `README.md`, `wire-protocol` and `host-sdk` in
  `docs/boards/frdm-imx95-m7.md`.
