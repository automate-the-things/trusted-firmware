### Added

- **A crypto provider over the i.MX 95 EdgeLock Enclave** (#1440 slice 3),
  `src/crypto/ele/provider.c`: a session, a key store, one volatile P-256 key
  generated in the enclave and its public key exported once; signing, the
  operator verify and random bytes in the enclave, SHA-256 in software,
  ES256 only. Counter, HMAC and image verify are unsupported, any enclave
  error fails the call closed, and no persistent key is asked for. It is in
  no image and claims no tier until the board's `ele` row. The model enclave
  answers the random message, and `test_ele_crypto_provider` drives the
  provider against it.
