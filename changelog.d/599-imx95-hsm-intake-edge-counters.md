### Added

- **The i.MX 95 HSM signal intake is tested on notifications and pins that
  pile up** (#599). `test/unit/test_imx95_hsm_intake.c` sends two S1
  notifications before one pass: one tamper edge over four passes; and two S5
  pins while HOTPLUG is high: one more edge, not two
  (`src/hal/cortex-m/imx95/hsm_intake.c`). Test only; the driver is unchanged.
