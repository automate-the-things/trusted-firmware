### Fixed

- **micro-ecc's AVR assembly declares the memory it touches** (Refs #55).
  `src/third_party/micro-ecc/patches/0004-avr-asm-memory-clobber.patch` adds
  `"memory"` to the clobbers of every `asm_avr.inc` block the build compiles;
  without it, under `-flto`, the ATmega2560's application signed wrong at
  micro-ecc levels 1 and 2. At level 2, the 2560's default, the soft root's
  ATTEST_CERT mint now verifies and takes 9.1 s on the boot's first mint and
  4.9 s after (`make p256-stages-run`). `make uecc-avr-vectors-run`, the first
  step of `integration-test-boot`, checks both levels on the 2560 under simavr
  against add and subtract edge vectors and RFC 6979 A.2.5. The soft-root
  enrolment rehearsal (`make integration-test-boot-enrol`) now passes: the
  attestation completes in about 4 s, inside the unchanged 10 s bound. The
  2560's application at level 2 is 39 540 / 65 536 bytes of flash.
