### Added

- **`docs/licence-allowlist` and the check that reads it** (Refs #1675):
  `scripts/licence_check.py <allowlist> <bom>...` fails on a component of a
  CycloneDX SBOM whose licence is missing or off the list. The list holds six
  licences and no exception. No make target or CI job runs the check on the
  project's own dependencies yet.
