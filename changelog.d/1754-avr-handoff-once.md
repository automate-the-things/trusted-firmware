### Fixed

- **`make lwip-upstream-check` fails when the archive host answers with an HTTP error or a certificate that does not verify** (#1754). Both were reported as `SKIP (no network: ...)` with exit 0, though nothing had been compared. A host that cannot be reached is still a SKIP.
- **`scripts/test_ci_tfm_wire_paths.py` checks the last file `TFM_PATHS` names** (#1754), and fails when it finds no named file to check.

### Changed

- **The CDI handoff address and the stack top of an AVR part are computed once** (#1754), in `mk/arch/avr.mk`, and the links of the application and of `tfw-boot` both use them. No image changes.
- **The refusals of `CRYPTO` and of `MEASURE_SOFT_CSR=1` on a board** (#1754) no longer end with an internal reference.
