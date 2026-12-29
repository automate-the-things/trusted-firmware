### Added

- **A host model of the RP2350's OTP block** (#1893). The model covers the ECC
  and raw rows, the guarded and unguarded read aliases, the lock words, SW_LOCK
  and the boot ROM's `otp_access`. The new header `rp_otp_calc.h` holds the
  OTP constants and arithmetic, tested against the model. No image reads or
  writes the OTP.
