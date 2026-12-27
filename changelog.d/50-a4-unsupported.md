### Changed

- **A4 on the i.MX 95 answers unsupported until go-xkms defines the seam**
  (#50). By the owner's answer to the row plan's question 5, the board's key
  wipe sends nothing to the enclave and answers `TFW_ERR_UNSUPPORTED` until
  go-xkms names the key store, its nonce and the keys or groups to delete;
  a host test pins it and keeps every A4 value in the board profile at 0.
  The bench leaves row #50: the row closes at simulator and CI level, and
  the bench on the production FRDM-IMX95 becomes its own row.
