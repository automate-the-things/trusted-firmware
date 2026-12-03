### Changed

- **The element simulator mints the version-2 alias claims set** (#283).
  `tfwsim-atecc608a` and `tfwsim-manifest` link the security-event record, so
  their alias certificate and attestation CSR now carry `eat_profile` and the
  record's Detached Submodule Digest under `submods`, as an image with the
  record does. Every other simulator, and every board image without the
  record, keeps version 1. The attestation CSR's CertificationRequestInfo
  digest for the simulator's test identity changes with it.
