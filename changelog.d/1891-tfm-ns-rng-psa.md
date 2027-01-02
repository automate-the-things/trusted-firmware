### Added

- **The STM32H573I-DK's Non-secure image draws its random words from TF-M**:
  built with `TFM_NS=1`, the image takes the key of its TCP sequence numbers and
  its DHCP transaction id from TF-M's crypto service, because TF-M keeps the RNG
  for the Secure side. When the service refuses, the Ethernet interface stays
  down. Every other image reads the RNG as before. No board has run this image.

### Fixed

- **A new TF-M build links the Non-secure image again**: the image was not
  linked again when only an object of TF-M's, such as its secure entry points,
  had changed.
