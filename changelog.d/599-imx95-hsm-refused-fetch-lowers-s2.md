### Added

- **The i.MX 95 S2 poll's edge after a refused fetch is tested** (#599).
  `test/unit/test_imx95_hsm_intake.c` now raises an S2, has the enclave refuse
  the next hsm_get_event, and pins that the session is kept and the following
  S2 is raised on its own pass, not deferred
  (`src/hal/cortex-m/imx95/hsm_intake.c`). Test only; the driver is unchanged.
