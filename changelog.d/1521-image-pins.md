### Changed

- **The toolchain image moves to the current Debian base and gosec v2.31.0**
  (#1521). `debian:trixie-slim` now names the index
  `sha256:faa19aad47c2bab02ff384beff2e98af8a452d6a089015a639b502e123d48979`, in
  `scripts/tool-pins.sh` and the devcontainer Dockerfile, and gosec goes from
  v2.30.0 to v2.31.0. The `golang.org/x/tools` v0.54.0 and `golang.org/x/net`
  v0.65.0 it builds with stay.
