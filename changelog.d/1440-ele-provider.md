### Added

- **The i.MX 95 enclave crypto provider** (row `imx95`, Refs #1440).
  `src/crypto/ele/` gives the `tfw_crypto_*` functions over the EdgeLock
  Enclave's messaging unit. Init opens a session, a key store and key
  management, generates one volatile P-256 key and exports its public key
  once. It refuses a zero MU base and sends nothing. Sign takes a digest,
  verify passes the operator key in the call, random comes from the enclave,
  and only ES256 is offered. Counter, HMAC and image verify are unsupported,
  and the tier stays none. Any enclave error fails the call closed, and no
  persistent key is asked for. It is host-tested against the model enclave
  only. No build selects it yet and the board's MU base is still zero.
