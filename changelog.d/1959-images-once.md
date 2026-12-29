### Changed

- **A CI run builds the esp32 image at most once.** Preflight looks once for
  the build `main` published for the same inputs. When there is none, the new
  `esp32-image` job builds the image and hands it to `esp32-build` and the
  `esp32-qemu-test` legs, which check its id. Before, each of those ten jobs
  built the 10 GB image itself when it found none. `esp32-qemu-dispatch.yml`
  does the same, and CI Gate requires the new job.
- **`IMAGE_BUILD=never`** makes `make docker-image-<family>` fail when it finds
  no copy of the image, with the image and the job that builds it in the
  message. Unset, it builds as before.

### Fixed

- **`main` publishes the esp32 and optee images again when the toolchain image
  is refused.** Their publish job waited for a green toolchain publish, so one
  scan finding in the toolchain image stopped all three.
