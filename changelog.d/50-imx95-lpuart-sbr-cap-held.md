### Fixed

- **The i.MX 95 M7's LPUART divisor search no longer refuses a low baud it
  can make** (#50). A ratio whose divisor passes the 13-bit SBR field is now
  tried at SBR 8191 instead of skipped, so 90 baud on the 24 MHz root is x32
  SBR 8191, 1.1 % fast, as the function's 3 % contract allows, instead of
  TFW_ERR_RANGE.
