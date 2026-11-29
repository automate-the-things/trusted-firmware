### Added

- **The STM32H573I-DK's PWM rows are tested field by field** (#599).
  `test/unit/test_board_stm32h573i-dk.c` checks that D6 and D5 resolve to
  TIM5's channels 1 and 2 on PH10 and PH11, and that only those two pins
  report a PWM state, none of them reserved (`boards/stm32h573i-dk/board.c`).
  Test only; the board table is unchanged.
