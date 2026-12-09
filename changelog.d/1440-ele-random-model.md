### Added

- **The i.MX 95 enclave's random message and a model enclave** (row `imx95`).
  `tfw_ele_get_random` asks the EdgeLock Enclave for random bytes. The enclave
  writes them to the caller's buffer, as the pinned imx-secure-enclave lays the
  message out. A session handle of 0 or a size of 0 is refused before anything
  is sent. A model of the enclave (`test/model/imx95_ele_model.c`) now answers
  on the register model's messaging unit. It handles the session, key store,
  key management, key generation, signing, export, verification and random
  messages. It signs with real P-256 under a key it keeps, so the host tests
  check a full sign, export and verify round trip. Nothing calls the layer yet.
  It is host-tested only; nothing has run on the board.
