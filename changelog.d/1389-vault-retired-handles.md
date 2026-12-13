### Fixed

- **A wiped vault handle is never issued again** (#1389, row
  `optee-vault-ta`). The vault TA's handle draw refused only live handles; a
  handle wiped by `WIPE` or `MAINT_WIPE_ALL` now stays on a retired list for
  the TA instance's life, so a draw that replays it draws again. A wipe never
  fails for the bookkeeping, and the retired handles are invisible to `FETCH`,
  `LIST`, `WIPE` and `MAINT_STATS`.

### Changed

- **Row `optee-vault-ta` is back in progress** (#1389), backendtest pending:
  it flips to shipped when go-enclave #549 runs its `backendtest` against the
  vault. The client binding needs Linux 5.8 or later in the normal world.
