### Fixed

- **An OP-TEE boot runs the present sources** (#1389). `make optee-run` and the
  `integration-test-optee*` targets booted whatever `optee-qemu` had built last,
  so a changed TA or check was tested in its old form. They now run
  `optee-qemu` first unless its output is from the present sources.

### Changed

- **The guest check proves that the vault keeps its items between sessions**
  (#1389, row `optee-vault-ta`). `tfw-ta-check` has a twelfth vault case,
  `vault-kept-alive`: an item stored through the only open session fetches back
  through a new one. A host test holds the key that `SEAL` and `UNSEAL` derive
  to be zero on every return. `docs/optee-trustzone/` and
  `tfw_vault_ta.h` say that a failed random source panics the TA and ends the
  instance and its items, and name `v0.5.2-alpha` as the tag that carries the
  vault TA. No change to either TA's behaviour.
