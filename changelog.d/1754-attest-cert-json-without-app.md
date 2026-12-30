### Fixed

- **`tfwctl --json attest-cert` prints a certificate from an image without an
  application** (#1754). It ended with an error on a version 3 certificate that
  has no `app` layer. It now prints `certificate` and `len` and leaves
  `app_evidence` out. Every other certificate whose evidence cannot be read
  still ends the command with an error.
