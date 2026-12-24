### Changed

- **The STM32H573I-DK onboarding ADR's audit states main (#599).** The
  NUCLEO-H563ZI row reads cross-built by CI, citing the `cortex-m` job's
  NUCLEO-H563ZI firmware step. The rows for running on the STM32H573I-DK,
  Ethernet and hardware crypto take the state the board page records, each
  citing its section or source path and keeping what is still not run there
  (the `CRYPTO=stm32h5` verify and hash on the kit, the outbound `tcp-listen`
  run). Remaining slices 1, 2, 5 and 8 are marked landed, and the sentence
  that nothing has run on either board now names the NUCLEO-H563ZI only.
  The NUCLEO-H563ZI page is re-dated.
