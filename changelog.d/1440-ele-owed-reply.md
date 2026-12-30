### Fixed

- **A reply the i.MX 95 enclave still owes is taken before the next request is
  sent** (row `imx95`, Refs #1440). After a request that ended in a timeout,
  `tfw_ele_call` waits for the whole late reply and drops it, then sends. When
  it does not come the call is `TFW_ELE_E_TIMEOUT` with nothing sent. A request
  that was written only in part refuses every call until `tfw_ele_init`. The
  crypto provider changes none of the enclave's buffers while a reply is owed,
  and a wipe sends no further delete or close until the reply comes. It has run
  against the model enclave only: the board's enclave channel is still zero.
- **`tfw_crypto_hmac` on the enclave tier takes an `out` that overlaps `data`.**
  It cleared `out` first, so the MAC was over a changed message. `out` is now
  written with the MAC on success and cleared on every refusal.
