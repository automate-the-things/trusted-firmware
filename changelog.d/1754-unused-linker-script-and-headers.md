### Removed

- **The STM32H5's own linker script, which no build used** (#1754). The STM32H5 boards link with `mk/arch/cortex-m/image.ld`, as before, and the comments in the other scripts name that file. No image changes.

### Changed

- **Twelve source files carry the licence header** (#1754): the two SPDX lines the files beside them have, in six Go tests, three C unit suites, `src/core/ota_floor.h` and tfwsim's `boot_host.c` and `sim_boot.h`.
