### Changed

- **The Cortex-M docs give the DICE partition's measured flash and RAM**
  (#608 slice 8 follow-up, ADR #15 F1). From CI run 47879440671 (tfm-secure
  job; TF-M v2.3.1 Profile Medium on the STM32H573I-DK, MinSizeRel,
  arm-none-eabi-gcc 14.2.1): 3536 B of flash and 4151 B of RAM by the link map
  (our archive only), 3672 B and 4192 B as the secure image's growth (with the
  manifest, the SPM tables and alignment), beside the stub's 580 B and 576 B.
  `docs/cortex-m/engineering.md` and `docs/boards/stm32h573i-dk.md` no longer
  carry the "reported by CI" placeholders.
