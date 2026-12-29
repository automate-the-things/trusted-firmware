### Added

- **`make sbom-go` writes a CycloneDX SBOM of each Go module** (Refs #1675):
  `sdk/go`, `xkms` and `test/integration/esp32`, each with one file for the
  modules it links and one that adds, with scope `excluded`, those only its
  tests link. The files are in `build/release/sbom`. The target runs offline,
  and an SBOM that `cyclonedx validate` refuses fails it.
- The toolchain image's module cache holds the `go.mod` files of the whole
  module graph, which `make sbom-go` reads, and the image build fails when `gh`
  does not start.
