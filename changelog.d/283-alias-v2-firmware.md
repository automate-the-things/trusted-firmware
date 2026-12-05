### Added

- **A firmware image that keeps the security-event record mints the
  version-2 alias claims set** (#283). `mk/firmware.mk` links
  `alias_tmpl_v2.c`, its claims encoder and the record's digest in place of
  `alias_tmpl_v1.c` when the image links the record (`HSM := 1` on the soft
  tier) and the alias builder; no board image links both today, so every
  shipped image keeps version 1's bytes. Each `ATTEST_CERT` takes the record's
  Detached Submodule Digest once; page reads and `ATTEST_CSR` serve what the
  mint took, and an unreadable record refuses the mint. Pinned by
  `test_alias_v2` and `test_csr_v2` against `TFWV_ALIAS_V2_CERT` and the new
  `TFWV_CSR_V2_CRI`.
