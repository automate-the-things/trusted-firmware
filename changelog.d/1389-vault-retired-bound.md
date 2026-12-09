### Changed

- **The OP-TEE vault TA's retired handles are bounded** (#1389). A TA
  instance draws at most `TFW_VAULT_RETIRED_MAX` (256) handles, live and
  retired together; a `STORE` past that answers
  `TFW_VAULT_TA_OUT_OF_MEMORY` until the instance ends, so a client that
  stores and wipes in a loop can no longer grow the TA's memory without
  limit, and a wiped handle is still never reissued.
