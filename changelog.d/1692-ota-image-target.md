### Fixed

- **`make tfm-ota-image` seals only the image it signed** (#1692). Each run
  builds in a directory of its own, and a first run fails if another run in the
  same `TFM_WORK` wrote the update while it built. The second run checks the
  manifest's span against the image as well as the trailer's.
