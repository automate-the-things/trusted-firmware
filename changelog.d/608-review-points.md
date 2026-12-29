### Fixed

- **`make help` prints every description whole** (Refs #608): a text with a
  `: ` of its own was cut there. A refused Cortex-M write now gives the
  `make board-record` command with the tool and the record directory of the run
  that refused, so the record it takes is the one the next run reads. `make
  boot-flash` on the STM32H573I-DK, the FRDM-MCXN947 and the Pico 2 W ends by
  saying that the plain build has no pinned key and no platform block, so the
  board halts silently, and names `make cortex-m-dk-image`.
- **A development BL2 is named as one** (Refs #608): the STM32H573I-DK's TF-M
  build gives a BL2 that runs without WRP and HDP on its own pages.
  `layout.env` records it as `BL2_PROTECTED=0`, and `make tfm-secure`,
  `make tfm-image-set` and `make tfm-flash` print a `DEVELOPMENT BL2` line. An
  image set gathered before this has no such field and is refused: run
  `make tfm-image-set` again.
