### Fixed

- **`make verify-vectors` refuses a literal it cannot read whole** (Refs #1713):
  a C vector that lost a `\x`, and a number with an expression after it, were
  read as if intact. Both now fail.
- **The status tables say when a valid request gets `TFW_ERR_CRC`** (Refs #1713):
  a damaged platform block or `tfw_floor` record, or an exchange with a secure
  element that failed its CRC. No status value changes.
