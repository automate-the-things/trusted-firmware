### Changed

- **`make sbom` writes one CycloneDX SBOM for each board and tier** (#1675), `build/release/<board>-<tier>.cdx.json`, and `make build` runs it. It lists the vendored trees the image's objects read, with the version and commit of their pin file, the compiler and the C library. `cyclonedx validate` checks each file, and a vendored source that `scripts/sbom-components.json` does not name fails the target. `build/release/sbom.json` and its format `trusted-firmware/sbom/v1` are removed.
