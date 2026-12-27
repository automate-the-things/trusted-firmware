### Changed

- **The ESP32 secure version is a number of its own** (#618).
  `ESP_SECURE_VERSION` (default 1) sets the app's `secure_version`, which the
  eFuse follows, in place of `ESP_IMAGE_VERSION`. A release raises it only when
  it closes a security hole, so the others burn no eFuse bit. The build refuses
  a value above 16 or above `ESP_IMAGE_VERSION`; layer 0 and `OTA_ACTIVATE`
  refuse an image whose `secure_version` is above its trailer's
  `image_version`, in place of one where the two differ. `OTA_INFO` reports the
  running image's trailer version as `image_version`.
