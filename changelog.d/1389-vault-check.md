### Added

- **The vault TA in the OP-TEE guest** (#1389, row `optee-vault-ta`).
  `make optee-qemu` builds `optee/vault` with the pinned dev kit and installs
  it beside the first TA; `OPTEE_VAULT_DATA_SIZE` (default 65536) sets its
  heap. `tfw-ta-check` now also opens the vault with a group login and runs
  eleven cases (store and fetch, wipe, fresh handles, a full heap, short
  buffer, wrong parameter types, unknown ids, refused maintenance and public
  logins); `make integration-test-optee` requires every line. The build
  marker is `.tfw-built-vault`, so an older cache rebuilds.
  `test_optee_vault_ta` runs the check against the TA on the host, and the
  crypto mock's `TEE_Malloc` takes a heap budget for out-of-memory tests.
