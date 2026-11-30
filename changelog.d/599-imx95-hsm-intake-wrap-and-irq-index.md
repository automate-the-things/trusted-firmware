### Added

- **The i.MX 95 HSM intake is tested across its counters' wrap and on another
  interrupt index** (#599). `test/unit/test_imx95_hsm_intake.c` carries the S1
  and S5 counters from 0xFFFFFFFF to 0: each is still one tamper or hotplug
  edge; and polls S2 with interrupt index 3: SESSION_OPEN carries 3 in word 1
  and get_event runs on the session it opened
  (`src/hal/cortex-m/imx95/hsm_intake.c`). Test only; the intake is unchanged.
