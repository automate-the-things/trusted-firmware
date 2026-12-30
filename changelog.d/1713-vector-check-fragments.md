### Fixed

- **`make verify-vectors` reads every input and frame as C and Go do**
  (Refs #1713): a SHA-256 or HMAC input with an escape split between two string
  fragments, a wire frame whose escape C reads longer than Go, a C string
  continued on the next line, and a C CRC result or frame with text after its
  literal passed or were dropped without a message. All now fail, and the
  message names the macro.
