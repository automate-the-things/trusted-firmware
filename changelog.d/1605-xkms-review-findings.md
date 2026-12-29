### Fixed

- **An invalid DeviceID pin is an error that renders** (row `xkms-adapter`). An
  empty `AttestationConfig.DeviceIDKey`, or one that is not an ECDSA P-256 key,
  is refused with `ErrTrustStoreInit` and a message; displaying it no longer
  panics.
- **One device under both `tfw` and `avr` is one conversation.** Every
  `xkms/avr` backend built on the same `*tfw.Device` shares one lock, so the two
  registrations of a migrating device no longer consume each other's replies.
- **Listed keys name their backend.** `ListKeys` of a provider built by the
  `tfw` or `avr` factory sets `KeyAttributes.Backend` to that name, so
  `xkms.Key` and `xkms.BackendFor` on those attributes reach the device and not
  the default backend.
- **`APP_REFERENCE` is data.** `make hw-test` and `make hw-enroll` pass it to the
  run only through the environment and refuse it, before the board run starts,
  unless it is 64 hex digits.
