### Changed

- **The ESP32-P4 design and the OTA ADR name the `tfw_floor` software floor**
  (row `ota`, #618). `docs/multi-arch/esp32-p4-design.md`: the partition list
  gains `tfw_floor`; `OTA_INFO` and `OTA_ACTIVATE` hold to the floor in force
  (`floor_now`), not the eFuse; the "Open (#618 slice 3)" note gives way to
  `settle_trial`'s order (floor, `VALID`, `tfw_auth` erased); the
  anti-rollback paragraph names the two-copy record. The ADR's decision 5
  table: the ESP32-P4 line names the record and keeps the eFuse secure version
  behind `TFW_L0_FUSE_FLOOR`. No eFuse is burned; which releases advance it is
  the owner's decision. Documentation only.
