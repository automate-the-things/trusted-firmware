### Changed

- **One lock per Docker daemon while a CI job loads an image** (#1959). Jobs
  that share a machine took turns under a lock file in the runner's cache. A
  job whose cache is read-only used a directory of its own, so two jobs held
  two locks and both loaded the image. The lock is now a container on the
  daemon, created and never started. A lock whose holder died is removed after
  `IMAGE_LOCK_STALE` seconds (300).
- **No private Go module in the ESP32 image** (#1959). It holds the modules of
  `sdk/go` and `test/integration/esp32` alone, fetched without credentials,
  and its build no longer runs the stage that has them.
- **`scripts/ci-image-cache.sh` v17** (#1959). It asks the registry for an image
  up to three times, and prints the last error without the registry token, a
  URL's query or an IP address. It gains `mirror`, `resolve third-party` and `pull third-party` for
  images of other publishers; nothing in this repository calls them yet.

### Fixed

- **The later jobs of a pull request's run need no registry for an image its
  first job pulled** (#1959). `scripts/ensure-image.sh` asks for the image by
  the digest the run recorded on the daemon. A pull request's job that would
  use another image than the rest of its run fails.
- **A main or merge queue job does not take a published image on a record
  alone** (#1959). It takes an image already on the daemon only when its id is
  the published digest, and otherwise pulls by digest and replaces the record.
