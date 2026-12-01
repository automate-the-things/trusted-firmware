### Added

- **The ESP32-P4's hmac-p256 tier mints the DICE alias certificate** (#48).
  `ATTEST_CERT` and `ATTEST_CSR` are linked on an architecture's own crypto
  tier, so the P4's DeviceID certifies an alias for go-xkms device-attest-01;
  with no UDS burned they answer NOT_PROVISIONED.
