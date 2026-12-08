### Changed

- **The STM32H573I-DK board page's open findings checked against main**
  (Refs #599, `docs/boards/stm32h573i-dk.md`). The 2026-11-17 "for an issue"
  lines now say what main holds: `make cortex-m-dk-image` builds the signed
  bench set (the plain `boot-flash`/`flash` path still writes no key or
  platform block); `make hw-test` has the DK's `boardImages` and
  `peerBoards` entries and resets through the probe (`HW_RESET`); `SYS`
  reporting unknown after a debugger reset is the decode's design, since a
  software reset counts only behind the firmware's reset-request mark. The
  ADC known-voltage and watchdog-period findings stay open on the bench.
  Docs only.
