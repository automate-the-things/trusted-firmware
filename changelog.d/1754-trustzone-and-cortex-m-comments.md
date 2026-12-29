### Changed

- **The TrustZone service and the Cortex-M HAL keep one copy of what they
  repeated** (Refs #1754). The half period of a tone (`cm_tone.h`), the stall
  bound of a network reply (`link_eth.h`) and the range check on a P-256 scalar
  (`p256_scalar.h`) are each one function, and the DICE certificate's page size
  is bounded in the core alone. No result changes. The comments of the DICE
  service, its crypto providers and its TF-M build say what the code does.
