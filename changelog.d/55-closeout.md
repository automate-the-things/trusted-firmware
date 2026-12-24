### Fixed

- **The Ethernet transport's requirement table is re-audited for the row's
  close-out** (#55): `docs/ethernet-transport/engineering.md` records the audit
  on main 696635f6, where every requirement a host build or host test can close
  is done and pinned by its named test, and every one still open needs the Mega
  on the bench, go-trusted-platform's device-facing endpoint or an owner
  decision. No status moved.
