### Changed

- **The OP-TEE design is now an architecture, an API and an engineering page**
  (#1691). `docs/optee-trustzone/README.md` is removed: its boundary,
  standards, pin, seam and open questions are in `architecture.md`, the two
  trusted applications' interfaces in `api.md`, and what is proven, the
  targets, the vault's guest cases, the tests, CI and the slices in
  `engineering.md`. The pages name `make -s optee-stack-key` as CI's cache key
  and the `OP-TEE [<leg>, optee-qemu, <targets>]` legs as the test jobs.
