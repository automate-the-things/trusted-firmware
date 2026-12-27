### Added

- **CI cross-builds the NUCLEO-H563ZI firmware** (#599). A
  `make firmware BOARD=nucleo-h563zi CRYPTO=soft` step in the toolchain image
  links and size-checks the board's application, so a board-data defect fails
  in CI and not on the bench. `scripts/test_ci_crypto_tiers.py`, run by
  `make scripts-test`, now also fails when a board that `LINT_ARCH_RUNS`
  (`mk/host.mk`) names as a `cortex-m:` entry has no `make firmware
  BOARD=<board> CRYPTO=<tier>` step for a tier in its profile's `BOARD_TIERS`.
