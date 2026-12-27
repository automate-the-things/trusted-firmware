### Fixed

- **The i.MX 95 M7's LPI2C master no longer drives a STOP onto a bus it
  lost** (#50). When lost arbitration and a NACK show in the same status
  read, the transfer now returns TFW_ERR_BUSY with no STOP queued, as the
  driver documents, instead of TFW_ERR_NACK followed by a STOP.
