### Fixed

- **The i.MX 95 enclave client refuses a device attestation layout whose
  fields share a word** (#50). A layout with the session, an address or the
  size inside the nonce's words, or two of them on one word, built a request
  with a field overwritten or the nonce ORed into it and sent it; it is now
  TFW_ELE_E_LAYOUT, unsent, as the event poll's shared-word layout already
  is. The board's layout is all zero, so nothing changes on the board yet.
