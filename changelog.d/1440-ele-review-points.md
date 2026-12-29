### Fixed

- **The enclave tier claims only what it has** (row `imx95`, Refs #1440).
  On `frdm-imx95-m7` with `CRYPTO=ele`, CAPS reports no tier and no algorithm
  until the enclave is up, and `ATTEST_CERT` and `ATTEST_CSR` are left out, as
  the provider has no public key to give them. `PROVISION=1` and `HSM=1` are
  refused with this tier: it has no provisioning backend, and the
  tamper-response engine is linked for `soft` alone.
- **A refused enclave response is drained.** `tfw_ele_call` left the words
  after a refused header in the messaging unit, where the next call took them
  for its own answer.
