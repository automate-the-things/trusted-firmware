### Added

- **The element simulator can mint the version-2 alias claims set** (#283).
  Built with `make TFWSIM_ALIAS_TMPL=v2`, `tfwsim-atecc608a` and
  `tfwsim-manifest` link the version-2 template, so their alias certificate
  and attestation CSR carry `eat_profile` and the security-event record's
  Detached Submodule Digest under `submods`, as an image with the record does.
  By default they stay on version 1, byte for byte as before, until go-xkms
  accepts version 2 in device-attest-01 and `xkms/` requires that release.
