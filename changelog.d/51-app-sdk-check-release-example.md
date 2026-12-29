### Fixed

- **`app-sdk-check` builds the example of the last release** (Refs #51). It built only the example of the current tree, so a change that broke an application written for the last release passed. It now also builds and runs the example as `v0.5.2-alpha` published it, from a snapshot in `test/app/release-v0.5.2-alpha/` that records its tag in `RELEASE`, with no git tag and no network. A failure names the release; the snapshot is never edited to pass. It is renewed at each release.
