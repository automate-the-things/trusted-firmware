### Fixed

- **`tfwprov --write-pubkey` claims no more than the part's answer proves**
  (row device-provisioning). A part that answers `UNSUPPORTED` to the write and
  to `PROV_INFO` has an eFuse UDS, or is a secure element whose older firmware
  reports the element's own error that way: the error now names both.
  A failed write or read-back no longer reads as a refusal: the error says that
  the slot's content is unknown, except after `BAD_STATE` and
  `PROTECTED_REGION`, which come before the request writes anything.
