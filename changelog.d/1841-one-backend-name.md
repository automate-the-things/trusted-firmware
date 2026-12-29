### Removed

- **The xkms adapter registers under one name, `tfw`** (row `xkms-adapter`,
  #1841). The second backend type, `avr`, is gone, and with it
  `xkms.AVRLegacyBackendType`, `xkms.RegisterAVRLegacyBackend`,
  `avr.LegacyBackendType` and `avr.NewLegacyKeyProvider`. go-xkms refuses a
  configuration that names `BackendConfigs["avr"]` (`ErrFeatureNotCompiled`) and
  a Key ID that starts with `avr:` (`ErrInvalidBackendType`), as long as no other
  module in the process registers a backend as `avr`. Write either again with
  `tfw`: `BackendConfigs["tfw"]`, `tfw:...`.
  A key listed by any backend of `xkms/avr`, one built with `avr.NewBackend`
  included, now carries `tfw` in `KeyAttributes.Backend`. A caller that registers
  an `avr.NewBackend` backend under a name of its own sets that field to its name
  before it passes the attributes to go-xkms.
