### Changed

- **`FuzzReplyParsers` reaches every Go SDK method that parses a reply**
  (row `host-sdk`, Refs #629). The target drove seven `Device` methods; it now
  drives every one that reads a reply payload, from `AnalogRead` to
  `AttestCSR`, with seeds at each reply's documented length and one byte
  short. `fuzz_reach_test.go` fails when an exported `Device` method is neither
  fuzzed nor exempt with its reason, so a new method cannot skip the target.
  The OTA (#618) and HSM (#50, #283) methods stay with their rows.
