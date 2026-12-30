### Fixed

- **The `esp32` image starts from the digest `ubuntu:24.04` names now, and
  upgrades the packages of its base** (#2031). The stage installed its own
  packages and left those of the base as they were, so `login` and `passwd`
  stayed at a version with CVE-2026-150246. A new `UBUNTU_REFRESH` value makes
  the cached layer run again.
- **`make deps-check` checks that base too** (#2031). `ESP_BASE_IMAGE` and
  `ESP_BASE_DIGEST` are pins in `scripts/tool-pins.sh`, the Dockerfile's defaults
  must match them, and a digest the tag no longer names is behind unless
  `HELD_ESP_BASE_DIGEST` gives the reason. The SBOM of the pins lists the base
  as `esp-base-image`.
