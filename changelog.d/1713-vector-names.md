### Fixed

- **`make verify-vectors` refuses a status that is a string, and two names that
  become one** (Refs #1713): `"\x19"` on one side was read as equal to the status
  number 19 on the other, and two vectors of one side whose names differ only in
  case or underscores were compared as one name. Both now fail, and the message
  gives the names.
