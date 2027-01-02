### Added

- **Package `xkms` names every error of the AVR backend** (#1554):
  `ErrAVRDeviceIDKeyMismatch` and `ErrAVRSecurityEventsUnavailable` are
  `avr.ErrDeviceIDKeyMismatch` and `avr.ErrSecurityEventsUnavailable`, so a
  caller that matches them needs no import of `xkms/avr`.
