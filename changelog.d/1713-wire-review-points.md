### Fixed

- **A frame with a bad CRC always ends an `OTA_AUTH` hold** (Refs #1713): a
  corrupted frame whose OP had bit 7 set left the authorization in place for
  the next command. It now ends the hold as any other corrupted frame does, and
  still gets no reply.
- **`make verify-vectors` checks the SHA-256, HMAC, CSR and `OTA_ACTIVATE`
  vectors** (Refs #1713): the script skipped them, so a changed literal passed.
- **The wire protocol pages match the firmware** (Refs #1713): `tfw-boot` gives
  no reply to an oversized `PING`, and a command can return `TFW_ERR_CRC` for a
  request that arrived intact.
