### Changed

- **The SUIT manifest refusal tests refuse for the reason each case names**
  (#1754): every refused command and parameter is well formed and in its map's
  key order, the refused parameters of `suit-install` include the image digest,
  and a command sequence the profile lacks is refused with a content the reader
  accepts elsewhere.
