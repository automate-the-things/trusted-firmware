### Added

- **The toolchain image carries the two CycloneDX tools** (#1675), pinned in `scripts/tool-pins.sh`: `cyclonedx-gomod` v1.12.0, built with `golang.org/x/net` at `XNET_VERSION`, and `cyclonedx` (cyclonedx-cli) v0.33.1, checked against its pinned SHA-256 (linux amd64 and arm64). `make deps-check` compares both with their latest release, and `make security` fails when either is missing.
