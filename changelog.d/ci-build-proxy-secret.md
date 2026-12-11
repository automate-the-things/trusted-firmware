### Security

- CI: the image builds take the module proxy chain (GO_BUILD_PROXY) as the `goproxy` BuildKit
  secret, never a build argument, so a self-hosted runner's module cache address no longer lands in
  the history or config of the toolchain, esp32, optee and integration images. mk/docker.mk writes
  the value to a private temporary file for each build and deletes it when the build returns; the
  integration image tag no longer hashes it (#1542).
