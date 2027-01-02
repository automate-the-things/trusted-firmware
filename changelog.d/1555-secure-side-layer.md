### Added

- **Under TF-M the secure image is a layer of its own in the evidence** (row
  `manifest-device-layers`, #1555 slice 6). `make tfm-secure`, `tfm-secure-dev`,
  `tfm-ns-image` and `tfm-ota-image` take `ALIAS_UCCS_V3=1`. The DICE partition then
  mints version 3 of the claims set with two layers: `"s"`, the secure image's
  hash, and `"fw"`, the non-secure image's, both from MCUboot's boot record. A
  record that lacks either mints no certificate. Each signed image has a reference
  CoSWID of its own, with its own tag-id, and an image whose hash does not match
  its bytes gets none. `DeviceLayers` in `sdk/go` reads the layer. Version 3 stays
  off by default, and the version 1 certificate is unchanged.
