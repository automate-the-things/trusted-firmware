### Fixed

- **`tfwprov --write-pubkey` claims no more than the part's answer proves**
  (row device-provisioning). A part that answers `UNSUPPORTED` to the write and
  to `PROV_INFO` has an eFuse UDS, or is a secure element whose older firmware
  reports the element's own error that way: the error now names both.
