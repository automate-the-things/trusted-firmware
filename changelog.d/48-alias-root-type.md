- The alias certificate's DiceTcbInfo carries the root type in `vendorInfo`
  (go-xkms `RootTypeVendorInfo`): software under the soft root, hardware on
  every other tier. The alias TBS grows by 15 bytes (v1 415, v2 520; one more
  under the soft root); the certificate vectors are derived by
  `xkms/avr/internal/vecgen`. go-xkms reports the root type only on the
  endorsed DeviceID path; a raw-key record still reads `RootTypeUnreported`.
  (#48)
