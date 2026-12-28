### Added

- **The `xkms/avr` backend trusts crypto tiers 4 and 5** (row `mcxn947`). A
  device reporting TrustZone (4) or SoC enclave (5), as mcxn947, i.MX95 and
  TrustZone-M Cortex-M devices do, no longer fails with
  `ErrUnknownCryptoTier`. Both rank with the secure element: hardware
  attestation, `SecurityLevelHigh`, hardware-bound, never above it. Tier 6
  and up is still refused.
