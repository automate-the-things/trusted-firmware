### Fixed

- **`tfwprov --write-pubkey` names the eFuse UDS only on a part that has one**
  (row device-provisioning). A secure element that refuses the write with its
  execution error also answers `UNSUPPORTED`, and the error said the part's UDS
  was an eFuse key. After that answer `tfwprov` now reads `PROV_INFO`, and says
  that the element refused the slot, that the part has no slots, or that its
  tier could not be read.
