### Added

- **`scripts/efuse_summary.py`, a read-only parser and differ for `espefuse
  summary`** (Refs #618). `diff BEFORE AFTER` exits 0 when no eFuse field
  differs and names each changed field otherwise, never printing a MAC, chip
  id or key value; esptool's banner is not compared. `floor` prints the
  secure-version (anti-rollback) field on the esp32c3 and esp32p4 and answers
  `unknown` for any other chip; `hash` prints a summary's SHA-256 for a bench
  record. A summary cut short is refused. The script reads text files only:
  it runs no esptool or espefuse command and burns nothing.
