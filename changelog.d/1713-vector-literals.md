### Fixed

- **`make verify-vectors` reads each vector literal strictly on both sides**
  (Refs #1713): text after a Go CRC value or frame, a C escape split between two
  string fragments, and an octal escape in a CSR vector were read as if intact.
  All now fail. A `//` comment after a C number is accepted.
- **The Go SDK's text for status 1 covers a valid request** (Refs #1713):
  `StatusErrCRC` reads "CRC error in the frame, a stored record or a secure
  element exchange". The number and the name do not change.
