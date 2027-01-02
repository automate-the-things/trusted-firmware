### Changed

- **`src/crypto/hsslms.h` names every refusal of `tfw_hsslms_verify`** (#1754).
  `TFW_ERR_UNSUPPORTED` is also the answer when a next level's key, which the
  signature carries, names another parameter set. The code is unchanged.
