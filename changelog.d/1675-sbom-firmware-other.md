### Added

- **The ESP-IDF, TF-M and OP-TEE images get a CycloneDX SBOM** (Refs #1675):
  `make esp32-build` writes `trusted-firmware.cdx.json` in its build directory,
  `make tfm-secure` writes `tfm_s.cdx.json` beside the secure image, and
  `make optee-qemu` writes one beside each trusted application. Each lists what
  the map of the image's link names, at the version of its pin. A linked
  component that `scripts/sbom-components.json` does not name, or a build that
  leaves no map, fails the target. The TF-M SBOM is checked with
  `cyclonedx validate`, so `make tfm-secure` now needs that tool. The ESP32 and
  OP-TEE images do not hold it, and those SBOMs are written unchecked. No
  release carries these files yet.

### Changed

- `scripts/sbom-components.json` gives more licences (Refs #1675), so
  `make licence-check` names a component's licence where it said `unknown`.

### Fixed

- The SBOM scripts read the whole value of a pin (Refs #1675), whichever
  assignment and quotes its file uses, and take a pin file's SHA-256 over its
  bytes. A missing pin or a missing `go` command stops them with a sentence, not
  a Python traceback.
