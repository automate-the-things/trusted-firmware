### Changed

- **CI: ci-template v1.91.2** (#1959). On a self-hosted runner a run builds the
  toolchain, integration and OP-TEE images once per machine, each under a tag of
  its own, so no run takes an image from another. On a hosted runner nothing
  changes. An edit of a pull request's title or body no longer cancels its
  signature check.
- **An `esp32` job uses the image by its id** (#1959). The builder exports the
  build it made, and the jobs that take it no longer read a tag another run may
  have moved. A pull request job takes an image already on the machine only when
  it is the one the run resolved.

### Fixed

- **The `esp32` image build in CI gets the module credentials** (#1959), as a
  build secret. It had none, so a build that had to fetch a private module
  failed.
