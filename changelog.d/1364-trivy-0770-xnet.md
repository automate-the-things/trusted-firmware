### Changed

- **The toolchain image's trivy and gosec build move past the trivy gate's findings** (DS-11202) in `scripts/tool-pins.sh`: trivy v0.76.2 -> v0.77.0 (both linux SHA-256 lines from upstream's `trivy_0.77.0_checksums.txt`), and gosec v2.30.0 now builds with `golang.org/x/net` v0.63.0 (new `XNET_VERSION`; v0.62.0 was named, but `golang.org/x/tools` v0.53.0 requires v0.63.0, added to the gosec `go get` in the devcontainer Dockerfile). The gate itself is unchanged.
