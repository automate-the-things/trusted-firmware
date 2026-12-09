### Added

- **`sdk/go` reads the version-2 claims set** (#283). `ApplicationEvidence`
  accepts a claims set carrying `eat_profile` (265) and `submods` (266) and
  answers the same 32 bytes it does for version 1. The new
  `SecurityEventDigest` returns the `submods` `"a6"` entry, the security-event
  record's Detached Submodule Digest, as the device wrote it; it reports no
  digest for a version-1 claims set and refuses a malformed `submods` or
  `eat_profile` with an `*EvidenceError`.
