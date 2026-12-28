### Removed

- **The unused linker script `mk/arch/cortex-m/stm32h5.ld`** (#1754): no build named it. The STM32H5 boards link with `mk/arch/cortex-m/image.ld`, as before, and the comments in the other scripts name that file. No image changes.

### Changed

- **Twelve source files carry the licence header** (#1754): the two SPDX lines the files beside them have, in six Go tests, three C unit suites, `src/core/ota_floor.h` and tfwsim's `boot_host.c` and `sim_boot.h`.
