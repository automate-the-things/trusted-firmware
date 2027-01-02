### Changed

- **`src/crypto/hsslms.h` names every refusal of `tfw_hsslms_verify`** (#1754).
  `TFW_ERR_UNSUPPORTED` is also the answer when a next level's key, which the
  signature carries, names another parameter set. The code is unchanged.
- **The HSS/LMS verifier is tested with trees of height 10** (#1754): one level,
  and two levels of heights 10 and 5, on literal signatures by test keys.
  A signed next key that names an unknown parameter set is refused by a test.
