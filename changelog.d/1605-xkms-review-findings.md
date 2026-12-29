### Fixed

- **An invalid DeviceID pin is an error that renders** (row `xkms-adapter`). An
  empty `AttestationConfig.DeviceIDKey`, or one that is not an ECDSA P-256 key,
  is refused with `ErrTrustStoreInit` and a message; displaying it no longer
  panics.
- **Two backends on one device are one conversation.** Every
  `xkms/avr` backend built on the same `*tfw.Device` shares one lock, so they
  no longer consume each other's replies.
- **Listed keys name their backend.** `ListKeys` sets `KeyAttributes.Backend` to
  `tfw`, so `xkms.Key` and `xkms.BackendFor` on those attributes reach the
  device registered as `tfw` and not the default backend.
- **`APP_REFERENCE` is data.** `make hw-test` and `make hw-enroll` pass it to the
  run only through the environment and refuse it, before the board run starts,
  unless it is 64 hex digits.
