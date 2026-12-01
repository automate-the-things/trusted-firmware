### Added

- **The i.MX 95 HSM signal intake is tested on batch order and header type**
  (#599). `test/unit/test_imx95_hsm_intake.c` fetches a batch with the AHAB
  event ahead of another event: one AHAB edge is raised; and feeds SCMI
  command and type-1 headers carrying the S1 protocol and message id: no
  tamper signal, while a notification with a token raises one
  (`src/hal/cortex-m/imx95/hsm_intake.c`). Test only; the intake is unchanged.
