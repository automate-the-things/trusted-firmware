### Added

- **`OTA_ACTIVATE` over the PSA Firmware Update API.** `src/tz/ota_fwu_psa.c`
  calls `psa_fwu_install` only after the image key's authorization names the
  staged image and the mode, and the install gate has accepted the trailer's
  signature, the security counter and the SUIT manifest. A refusal installs
  nothing. Modes 0 and 1 both install at the next reset; in mode 1 the
  non-secure client makes that reset after the reply. The gate is the i.MX 95
  board's, now `src/core/ota_gate_trailer.c` for both. (#1692)
