### Changed

- The hardware-test `PWM` row times its own pin on the ESP32-P4 and the STM32H573I-DK: after setting duty 128 it captures the pin and wants the period within 5% of the HAL's 1 kHz and the high time within 5% of the period of 128/255. On a simulator and on the AVR boards the row is unchanged (Refs #48).
