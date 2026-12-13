### Changed

- **The Go unit, coverage and lint targets take `GO_TEST_PKGS` and
  `GO_LINT_PKGS`.** Set to repo-root-relative package paths
  (`./sdk/go/cmd/tfwctl ./xkms/avr`), `sdk-test`, `sdk-coverage`,
  `xkms-test`, `xkms-coverage`, `go-golangci` and `xkms-security`'s
  golangci-lint run only the selected packages, each from its own module, and
  print one line for a module the selection does not reach. Lint takes
  `GO_LINT_PKGS`, or `GO_TEST_PKGS` when that is unset. Unset, or `./...`,
  runs every package as before, so the CI template's affected-package
  selection now applies to this repository.
