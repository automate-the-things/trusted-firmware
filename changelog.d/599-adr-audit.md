### Changed

- **The STM32H573I-DK onboarding ADR states what main has** (#599). Row 14
  (the TF-M secure world) is now partial: built and link-checked in CI by the
  `tfm-secure` job, with `make tfm-image-set` and `make tfm-flash` in place,
  and not yet run on the board. Row 18 and remaining slices 6 and 7 name the
  files on main and what is left, and record owner ruling 1881: TZEN and the
  secure watermark may be set and regressed on the dev board, nothing
  permanent. `docs/cortex-m/engineering.md` agrees: R9 records the 2026-11-17
  bench run, and its remaining slices name the TF-M bench run.
