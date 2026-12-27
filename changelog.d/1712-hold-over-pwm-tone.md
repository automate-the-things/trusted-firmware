### Fixed

- **A timed hold reverts its pin when PWM or a tone was driving it** (#1712): `TIMER_SET` on a pin under PWM or a sounding tone answered `TFW_OK`, but the compare unit kept driving the pin, so it neither held the level nor reverted. `TIMER_SET` now disconnects the PWM or stops the tone first. A disconnect the HAL refuses returns the HAL's status and arms nothing.
- **`PWM_WRITE` and `TONE` on a pin with an armed timer answer `TFW_ERR_BUSY`** (#1712), at any duty and any rate, where they took the pin and the revert was lost. `NO_TONE` then answers `TFW_OK` and leaves the hold alone. The pin is free again after the revert or `TIMER_CANCEL`.
- **The first of `PWM_WRITE` and `TONE` keeps a pin on every board** (#1712): the later of the two on the same pin answers `TFW_ERR_BUSY`, where it took the pin over before. Send `NO_TONE`, or `PWM_WRITE` with duty 0, first.
