### Added

- **`make tfm-ota-image`, the update image of a TF-M board** (#1692). It signs
  our non-secure image for MCUboot's download slot and seals it, with its SUIT
  envelope and trailer, into the stream `ota-stage` sends. `IMAGE_VERSION=<n>`
  is the trailer's version, the manifest's sequence number and MCUboot's
  security counter; `make tfm-ns-image` takes it too. It refuses a board whose
  profile names no `TFM_OTA_SRCS`, and no board names it yet.
