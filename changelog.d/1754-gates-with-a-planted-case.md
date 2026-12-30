### Added

- **`make lint-no-vtable`** (row `device-capabilities`, #1754), part of
  `make lint`: a function pointer that carries a HAL function's name, or a HAL
  function's address kept in a table or a variable, fails with `path:line` and
  the rule. Callback parameters stay legal.
- **`scripts/spec-roadmap-check.py` reads the `docs/` folders** (row
  `docs-match-main`, #1754): each is linked from `docs/README.md`, and each
  feature folder is in a row of `docs/SPEC.md`.

### Fixed

- **`make sdk-verify` refuses every in-house module** (row `host-sdk`, #1754),
  not only names that begin with `go-` or `xkey`, and fails when `go list` does.
- **`make release-alpha` prints `run next:` and the command** (#1754).
