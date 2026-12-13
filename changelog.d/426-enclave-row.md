### Added

- **The FRDM-MCXN947 builds an enclave row, `CRYPTO=enclave`, CAPS tier 5**
  (Refs #426). Its crypto provider (`src/crypto/mcxn94x/provider_els.c`)
  makes the DeviceID inside the EdgeLock subsystem's ELS, from the CDI slot
  that tfw-boot's `BOOT_TIER=enclave` leaves. It signs the evidence ES256
  there, and only the public key leaves ELS. `firmware-matrix` and a CI step
  build the row. It is host-tested over the ELS register model; no board has
  run it yet.
