### Changed

- **`go mod verify` runs nightly, not on the PR or queue path** (ci-template
  v1.80). The CI Lint job no longer runs `make go-mod-verify` or xkms's
  `go mod verify`; `scans.yml` runs both in the nightly scans beside gosec, and
  a failure joins the scans' `security` issue. golangci-lint, gofmt, vet and
  the other lint gates stay on the PR. The Lint job is now named
  `Lint [golangci-lint]`.
