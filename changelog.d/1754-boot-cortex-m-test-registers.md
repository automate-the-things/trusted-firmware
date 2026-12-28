### Changed

- **The Cortex-M register suites share one stand-in `cm_regs.h`** (#1754): it is `boot/hal/cortex-m/test/cm_regs.h`, on the include path of the mps2, RP2350, MCXN947 and STM32H5 suites that took it from the RP2350's or the mps2's test directory. A suite that defines no interrupt mask or barrier still proves its driver calls none: the call does not link. Tests only.
- **The RP2350 and the MCXN947 share one flash read-modify-write** (#1754): `boot/hal/cortex-m/flash_overlay.h` reads a sector, lays the bytes over it and hands it back to the part's own erase and program. Each part keeps its bounds check, and the MCXN947 its read-back. No behaviour changes.
