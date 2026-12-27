### Fixed

- **The i.MX 95 enclave client refuses a delete-key layout whose fields share
  a word** (#50). A layout with the key id on the handle's word, or the flags
  on the handle's or the key id's word, built a request with the handle
  overwritten or the strict flag ORed into it and sent it; it is now
  TFW_ELE_E_LAYOUT, unsent, as the event poll's shared-word layout already
  is. The board's layout is all zero, so nothing changes on the board yet.
