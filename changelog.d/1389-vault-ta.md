### Added

- **The vault trusted application, `optee/vault/`** (#1389, row
  `optee-vault-ta`). `tfw_vault_ta.c` wraps the access rules of
  `tfw_vault_core.c` in the GP entry points: one instance kept alive across
  sessions, a session opened only with a group or application login, the
  caller's identity read on every command, each command's `paramTypes`
  checked before any parameter is read, a handle copied in once, an unknown
  id answering `TEE_ERROR_NOT_SUPPORTED`, and every item zeroed and freed when
  the instance ends. `user_ta_header_defines.h`, `Makefile` and `sub.mk` build
  it with the TA dev kit; the heap (`TFW_VAULT_DATA_SIZE`) and the maintenance
  identity (`TFW_VAULT_MAINT_LOGIN`, `TFW_VAULT_MAINT_UUID`; none by default)
  are set at build. `test_optee_vault_ta` drives the TA through the TEE
  Client API and `test/mock/gp_bridge.c`, which now selects the TA's UUID and
  instance model and reports a client identity per session. Building and
  installing the TA in the OP-TEE image is a later slice.
