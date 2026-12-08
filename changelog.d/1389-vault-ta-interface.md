### Added

- **The vault trusted application's interface, `optee/ta/include/tfw_vault_ta.h`**
  (#1389, row `optee-vault-ta`, for go-enclave #549). Interface version 1 under
  UUID `5d6a0cd6-896f-4bf2-853c-320dfd1fd741`: `GET_INFO`, `STORE` (1 to 4096
  bytes, answers a 16-byte random handle), `FETCH`, `WIPE` and `LIST` on the
  caller's own items, and `MAINT_STATS` and `MAINT_WIPE_ALL` for one
  maintenance identity fixed at build, with their parameter layouts, GP status
  codes and item bounds. Access model per owner decision, ruling 1876, item
  491: a session opens only with a group or application login (public
  refused); an item is bound to the client that stored it, and another
  client's handle answers `TEE_ERROR_ITEM_NOT_FOUND`. Items live in
  secure-world RAM only and are lost at reboot; the TA holds no key.
  `optee/vault/tfw_vault_core.c` holds the access rules for the TA to wrap;
  `test/unit/test_optee_vault_ta.c` pins every literal to
  `optee/testdata/vault_vectors.h` and drives the rules. The TA itself is a
  later slice.
