### Added

- **A model of the i.MX 95 EdgeLock Enclave for host tests** (#1440,
  slice 2). `test/model/imx95_ele_model.c` answers the landed enclave
  messages (session, key store, key management, key generation, signature
  generation, public key export, signature verification) on the register
  model's ELE MU, in the words of the pinned imx-secure-enclave, and signs
  with real P-256 under a key only it holds. `test_imx95_ele_mu` now runs
  the `tfw_ele_*` calls end to end against it: a signature verifies under
  the exported key, and a changed digest or signature is refused.
