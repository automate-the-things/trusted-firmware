### Removed

- **The xkms adapter registers under one name, `tfw`** (row `xkms-adapter`,
  #1841). The second backend type, `avr`, is gone, and with it
  `xkms.AVRLegacyBackendType`, `xkms.RegisterAVRLegacyBackend`,
  `avr.LegacyBackendType` and `avr.NewLegacyKeyProvider`. go-xkms refuses a
  configuration that names `BackendConfigs["avr"]` and a Key ID that starts with
  `avr:`. Write either again with `tfw`: `BackendConfigs["tfw"]`, `tfw:...`.
  A key listed by any backend of `xkms/avr`, one built with `avr.NewBackend`
  included, now carries `tfw` in `KeyAttributes.Backend`.
