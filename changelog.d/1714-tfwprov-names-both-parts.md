### Fixed

- **`tfwprov` names both parts that answer `PROV_INFO` with `UNSUPPORTED`**
  (row device-provisioning). `--dry-run`, `--verify` and `--commit` printed
  `eFuse UDS, no secure element` for an element with older firmware too. The
  tier line and the refusal of `--config` now name both parts.
