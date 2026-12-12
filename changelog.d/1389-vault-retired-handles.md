### Fixed

- **A wiped vault handle is never issued again** (#1389, row
  `optee-vault-ta`). The vault TA's handle draw refused only live handles, so
  a handle wiped by `WIPE` or `MAINT_WIPE_ALL` could be drawn again. Each
  handle now carries the TA instance's 64-bit serial, so no handle repeats
  while the instance lives, and a wipe never fails for the bookkeeping.

### Changed

- **Row `optee-vault-ta` is back in progress** (#1389), backendtest pending:
  it flips to shipped when go-enclave #549 runs its `backendtest` against the
  vault. The client binding needs Linux 5.8 or later in the normal world.
