### Fixed

- **The private-key test of `sdk/go` reads cgo and `// +build` files as the go command does (#1715).** `TestSDKHoldsNoPrivateKey` leaves a file that imports `C` out of the builds without cgo, so it does not hide a `crypto/ecdh` value in its `!cgo` counterpart, and takes the tags of `// +build` lines where a file has no `//go:build` line. `TestUsageNamesEveryDispatchedVerb` compares the whole syntax of the second entry on a usage line, so a description that begins with a verb is not an entry.
