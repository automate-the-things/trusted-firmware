### Fixed

- **The ADR and design pages say what the code builds** (#1691). The Cortex-M
  and multi-arch board ADRs and the `stm32h5` SPEC line describe the boards,
  tiers and regions the build has. The OTA image-format ADR names the
  `BOOT_SUPPORTED` rows each AVR board boots, the 2560's region and RAM
  budget, the 328P's budget and its build without PREV, the confirm request
  tfw-boot settles at reset, the activation answers and the serial-only
  `OTA_INFO`. The Ethernet ADRs and test matrix give the allow-list the link
  admits. The ESP32-P4 page gives layer 0's version and anti-rollback checks
  and its keys, and the i.MX 95 page its SoC drivers and SCMI channel. Dates,
  rulings and change history are taken out of the body text.
- **The feature pages say what the code does** (#1691). The OTA pages
  (`docs/ota/README.md`, `architecture.md`, `engineering.md`, the image-format
  ADR) and plans 52 and 618 point at #618, give the 2560's default boot and
  application rows, and say the wire's `OTA_ACTIVATE` does not check the
  measurement that failed its trial. `docs/optee-trustzone/README.md` and plan
  1389 give the row's status, `UNSEAL`'s out-of-memory answer, the group login
  and `STORE`'s answers. `docs/multi-arch/imx95-design.md` and
  `docs/boards/frdm-imx95-m7.md` say where IMX95RM stands;
  `docs/esp32-p4/engineering.md` and plan 48 give layer 0's software floor and
  how the eFuse floor is turned on; plan 426 gives the MCXN947's enclave tier;
  the OPTIGA and RP2350 ADRs say what is built. The capability, DICE,
  provisioning, HSM self-defence, Ethernet and onboarding pages give the EEPROM
  read gate, the soft root without a handoff, the commit's repeat steps, the
  wipe rule, the default-row test and the netcfg row.
  `docs/development/hardware-enrollment.md` says when a soft root enrolls, and
  `docs/boards/stm32h573i-dk.md` and `docs/cortex-m/architecture.md` give the
  board's TZEN and that tfw-boot does not run under TF-M.
