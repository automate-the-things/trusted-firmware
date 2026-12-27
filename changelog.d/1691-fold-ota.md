### Changed

- **The OTA overview is part of the architecture and engineering pages**
  (#1691). `docs/ota/README.md` is gone: its standards, slot layout per board
  class, update sequence, rollback cases, anti-rollback floor per tier, seams
  and open questions are in `docs/ota/architecture.md`, and its items 1 to 14
  and the ATmega2560 manifest-check measurement in `docs/ota/engineering.md`.
  The SPEC row, plans 52 and 618, the ADR, the ESP32-P4 pages and the
  `OTA_MANIFEST=1` refusal in `mk/firmware.mk` point at the new places. The
  public-surface table gives the newest `sdk/go/v*` tag as the release version
  of the Go SDK and `tfwctl`.
