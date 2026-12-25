### Added

- **Every green push to `main` becomes a GitHub pre-release** (#1772).
  `release-on-push.yml` runs the release gates on the commit, builds the files,
  and only then tags `vX.Y.Z-alpha` and `sdk/go/vX.Y.Z-alpha` and publishes. A
  failed gate uses no version. A release holds each board's default images with
  their provenance manifests, `tfwctl` and `tfwprov` for four platforms,
  `LICENSE` and `SHA256SUMS`; `make release-assets VERSION=<v>` writes the same
  files locally. `make release-alpha` no longer cuts these tags
  ([releasing.md](docs/development/releasing.md)).
