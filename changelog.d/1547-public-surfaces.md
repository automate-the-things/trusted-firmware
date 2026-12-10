### Added

- **The public-surface inventory** (#1547): `docs/public-surfaces.md` lists
  every public surface with where it is defined, its version source and current
  value, the guard that covers it today, and the compatibility policy before
  and from the v1 release-candidate freeze. `make scripts-test` fails when a
  version the table names is missing from the code or holds another value.
- **Status-code and `tfwctl` output guards** (#1547): `sdk/go/status_mirror_test.go` fails when `include/tfw/status.h` and the SDK's Status constants disagree, and the `tfwctl` tests compare the usage text and every verb's text and JSON output with goldens in `sdk/go/cmd/tfwctl/testdata/` (`-update` rewrites them).
