### Fixed

- **`make tfm-ota-image` seals only the image it signed** (#1692). Each run
  builds in a directory of its own, and a first run fails if another run in the
  same `TFM_WORK` wrote the update while it built. The second run checks the
  manifest's span against the image as well as the trailer's.
- **`make tfm-ota-image` makes only a development image** (#1692). It signs for
  BL2 with the TF-M build's development key, so both runs now need
  `IMAGE_FLAGS=0x01`, which marks a development image in the trailer.
- **`make image-tbs` and `make image-seal` stop on a board only TF-M starts**
  (#1692), and name `make tfm-ota-image`. They would have sealed the raw image,
  which BL2 refuses.
