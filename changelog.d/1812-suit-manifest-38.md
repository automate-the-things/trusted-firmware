### Changed

- **The SUIT manifest is held to draft-ietf-suit-manifest-38** (#1812). The
  pinned copy is revision 38 and the pages name it. The manifest's format and
  its signed bytes are unchanged, so an envelope signed before still verifies.
  Tests now fix the signed bytes, the SUIT_Digest array under one byte-string
  head, in the reader and in `tools/suit-emit/`. They also hold the refusal of
  every command, condition and parameter outside the profile, with
  `suit-parameter-soft-failure` set or not.
