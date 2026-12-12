### Added

- **`make tfm-layout`, checked in CI** (#608 slice 9). It prints BL2_AT, S_AT
  and NS_AT from the TF-M build's `flash_layout.h`
  (`scripts/tfm-flash-layout.sh`), checked by `scripts/tfm-layout-check.sh`:
  each address once, distinct, inside the STM32H573's flash. `tfm-image-set`
  runs the same command. CI's tfm-secure job runs it on the TF-M v2.3.1
  checkout it builds and puts the layout in the job summary, so a macro name
  TF-M does not define fails the job rather than the bench run.
