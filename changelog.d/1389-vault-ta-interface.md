### Added

- **The vault trusted application's interface, `optee/ta/include/tfw_vault_ta.h`**
  (#1389, row `optee-vault-ta`, for go-enclave #549). Interface version 1 under
  UUID `5d6a0cd6-896f-4bf2-853c-320dfd1fd741`: `GET_INFO`, `STORE` (1 to 4096
  bytes, answers a handle), `FETCH` by handle and `WIPE` by handle, with their
  parameter layouts, GP status codes, item bounds and handle rule. Items live
  in secure-world RAM only and are lost at reboot; the TA holds no key.
  `test/unit/test_optee_vault_ta.c` pins every literal to
  `optee/testdata/vault_vectors.h`. The TA itself is a later slice. The
  access model (any client that opens the TEE device can use any handle) is
  open with the owner, and consumers do not pin version 1 until it is answered.
