### Fixed

- **`tfwctl -h` names every command, and the private-key test of `sdk/go` misses less (#1715).** The usage text gains `ota-confirm` and the `--sig` and `--sig-file` of `ota-activate`, and lists the commands a device answers over Ethernet; `TestUsageNamesEveryDispatchedVerb` fails on a dispatched command the text leaves out. `TestSDKHoldsNoPrivateKey` knows the private-key names of `crypto/dsa` and `crypto/mlkem`, and resolves what `GenerateKey` and `NewPrivateKey` are called on across the files of a package, so a `crypto/ecdh` curve declared in another file is reported.
