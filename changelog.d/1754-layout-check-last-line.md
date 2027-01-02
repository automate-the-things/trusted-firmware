### Fixed

- **The TF-M layout check reads a last line without a newline** (#1754).
  `scripts/tfm-layout-check.sh` dropped it, so a repeated field or an unknown
  line there was not refused.
