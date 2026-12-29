### Changed

- **`make boot-release-image` never replaces a recorded release image** (#1547): `RELEASE=<tag>` names the file (default `v$(VERSION)`); the target refuses, before building anything, a file that exists and a name that does not start with `v` or holds a `/`.
