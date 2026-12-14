### Added

- **Host tests run the ci.yml `Balanced runner pool (ruling 1137)` step through the v1.63 main-only runner labels and the v1.62 queue-age overflow** (#1045) in `scripts/test_ci_runner_expr.py`: main-only labels both set and valid take those labels with no API call; unset, partial or invalid labels fall back to the v1.62 balance; the overflow case covers a public against a private repository, the 600 s limit and a full hosted pool. Test-only: no workflow changes.
