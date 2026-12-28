### Fixed

- **`make help` prints every description whole** (Refs #608): a text with a
  `: ` of its own was cut there. A refused Cortex-M write now gives the
  `make board-record` command with the tool and the record directory of the run
  that refused, so the record it takes is the one the next run reads. `make
  boot-flash` on the STM32H573I-DK, the FRDM-MCXN947 and the Pico 2 W ends by
  saying that the plain build has no pinned key and no platform block, so the
  board halts silently, and names `make cortex-m-dk-image`.
