### Changed

- **The ESP32-P4 design and the OTA ADR name the `tfw_floor` software floor**
  (row `ota`, #618). `docs/multi-arch/esp32-p4-design.md`: the partition list
  gains `tfw_floor`; `OTA_INFO` and `OTA_ACTIVATE` hold to the floor in force
  (`floor_now`), not the eFuse; the "Open (#618 slice 3)" note gives way to
  `settle_trial`'s order (floor, `VALID`, `tfw_auth` erased); the
  anti-rollback paragraph names the two-copy record. The ADR's decision 5
  table: the ESP32-P4 line names the record and keeps the eFuse secure version
  behind `TFW_L0_FUSE_FLOOR`. No eFuse is burned; which releases advance it is
  the owner's decision.
- **A host test pins that an ESP32 confirm with a bad signature is refused**
  (#618 slice 6): `test_a_confirm_request_with_a_bad_signature_is_refused` in
  `test/unit/boot/test_boot_l0_esp32.c`; layer 0 already verified it, so no
  firmware change.
- **`docs/ota/engineering.md` names the tests that pin slices 7 and 8 on
  main** (#618): rows 28 and 37, and row 45's deadline cases.
