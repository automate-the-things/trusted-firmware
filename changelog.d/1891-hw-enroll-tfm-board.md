### Added

- **`make hw-enroll HW_TFM=1` enrols a TF-M board** (#1891). With
  `DEVICEID_CERT=<pem>`, the board's DeviceID certificate and the root it
  chains to, the run anchors on the certificate the control plane's record of
  the board holds. It refuses a certificate for another DeviceID, and a board
  whose alias certificate that DeviceID did not sign. Without
  `ACME_DIRECTORY` the file may be left out, and the run issues the
  certificate itself. `make hw-enroll` without `HW_TFM=1` is unchanged.
