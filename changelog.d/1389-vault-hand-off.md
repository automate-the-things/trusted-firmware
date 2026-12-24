### Changed

- **The vault TA handed off** (#1389, row `optee-vault-ta`).
  `docs/optee-trustzone/README.md` marks the vault built, with the CI jobs
  `OP-TEE stack [optee-tools, optee-qemu]` and
  `OP-TEE [optee-qemu, integration-test-optee]` as its proof, and names the
  version go-enclave #549 pins: interface version 1
  (`optee/ta/include/tfw_vault_ta.h`) at the first trusted-firmware release
  tag after #1424 merges. `docs/plans/1389.md` records option (a) as decided
  by owner ruling 1876 item 491 and as built: group or application logins,
  16-byte random handles, the maintenance command set.
