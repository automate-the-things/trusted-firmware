// SPDX-License-Identifier: AGPL-3.0-or-later

package main

import (
	"fmt"
	"math"
	"slices"
	"testing"

	"github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/jeremyhahn/trusted-firmware/sdk/go/internal/peer"
)

// peerBoard is what the scenarios have to know about the board they talk to:
// pin numbers and what the board's own profile says about them. tfwsim is
// compiled against the 328P's profile; `make hw-test` names the board on the
// port.
type peerBoard struct {
	// resetCause is what SYS_INFO reports after the connect. tfwsim starts
	// from power-on. A real board was just reset through DTR, and its stock
	// bootloader cleared MCUSR before the application could latch it, so the
	// honest answer is unknown (src/hal/avr/hal_sys.c). It holds only where
	// Start resets the peer: see causes.
	resetCause tfw.ResetCause
	// heldCauses are what a board found running (a TCP wire, no reset) may
	// report: the cause of its last boot, which the run did not choose. Nil
	// means the board is always reset on connect and reports resetCause.
	heldCauses []tfw.ResetCause
	ledPort    uint8          // the LED pin 13's port index
	ledBit     uint8          // and bit
	ledPWM     tfw.PWMSupport // what pin 13's compare unit, if any, is doing
	analog     uint8          // a pin with an ADC channel and a digital port
	adcPin     uint8          // the ADC pin the descriptor scenario reads
	adcChannel uint8          // adcPin's channel
	adcPort    bool           // whether adcPin has a digital port
	adcAnalog  bool           // adcPin has a port but is flagged analog only, not digital
	adcOnly    int            // how many pins are ADC inputs with no digital port
	tickPin    int            // a compare-unit pin whose timer is the millisecond tick; -1 where no PWM pin is spent on it
	noPWMPin   uint8          // a digital pin with no compare unit at all
	pwmPin     uint8          // a PWM pin with a free unit, which accepts a duty
	ledPin     uint8          // the pin the board's table flags as its LED; with noLED, a plain GPIO
	noLED      bool           // the board has no LED: ledPin is a plain digital pin, TFW_PIN_DIGITAL alone
	txPin      int            // the UART's transmit pin; -1 where the UART is not in the pin table
	timerPin   uint8          // a digital output the timer scenario drives and reads back
	pulsePin   uint8          // a digital pin nothing drives, so pulse-in times out
	tonePin    uint8          // the board's TFW_TONE_PIN, the one pin TONE drives
	// spiSelect is the pin SPI_XFER takes as the select in the loopback
	// scenario (#569): a free digital pin the table allows as a select, never
	// the LED pin, the bus's own pins or an Ethernet or OTA-store select. -1
	// where the board has no SPI or the select is not derivable from the tree.
	spiSelect int
	// pwmHz is the frequency the HAL's PWM runs pwmPin at: PWM_HZ in
	// src/hal/esp32/hal_pwm.c, TFW_H5_PWM_HZ in
	// src/hal/cortex-m/stm32h5/h5_calc.h. TestFirmwarePWM times the pin
	// against it on hardware. Zero means the row does not measure on this
	// board: on the AVRs a capture on a timer pin is not proven to leave
	// the compare output running.
	pwmHz uint32
}

// causes are the reset causes the SYS row accepts: resetCause on a board the
// run resets, heldCauses on one it finds running.
func (b peerBoard) causes(resets bool) []tfw.ResetCause {
	if resets || b.heldCauses == nil {
		return []tfw.ResetCause{b.resetCause}
	}
	return b.heldCauses
}

var peerBoards = map[string]peerBoard{
	"atmega328p": {
		resetCause: tfw.ResetPowerOn,
		ledPort:    0, ledBit: 5, ledPWM: tfw.PWMNone, // PB5
		analog: 14,                                // A0, PC0
		adcPin: 20, adcChannel: 6, adcPort: false, // A6
		adcOnly: 2,               // A6 and A7
		tickPin: 5, noPWMPin: 13, // OC0B
		pwmPin: 9, // OC1A
		ledPin: 13, txPin: 1, timerPin: 2,
		pulsePin: 9, tonePin: 11, // OC2A, PB3
		// boards/atmega328p/board.c "7  D7  PD7": plain digital. Not D10
		// (PB2, the hardware SS, flagged TFW_PIN_ETH: the WIZnet's select).
		spiSelect: 7,
	},
	"atmega2560": {
		resetCause: tfw.ResetUnknown,
		ledPort:    1, ledBit: 7, ledPWM: tfw.PWMSystemTick, // PB7, OC0A
		analog: 54, // A0, PF0
		adcPin: 54, adcChannel: 0, adcPort: true,
		adcOnly: 0,               // every ADC input on the Mega is also a digital pin
		tickPin: 4, noPWMPin: 22, // OC0B; PA0
		pwmPin: 9, // OC2B
		ledPin: 13, txPin: 1, timerPin: 2,
		pulsePin: 9, tonePin: 10, // OC2A, PB4: not the 328P's 11
		// boards/atmega2560/board.c "22  D22 PA0": plain digital. Not D53
		// (PB0, the hardware SS, flagged TFW_PIN_ETH).
		spiSelect: 22,
	},
	// The STM32H573I-DK's 13-pin table as #535 ran it (row 543): LD1 to LD4
	// (pins 0-3, lit low), D6 and D5 on TIM5 (4, 5), A0-A5 (6-11) analog
	// only, D3 the tone (12, TIM3, no PWM). SYS reports the last reset as
	// unknown, after a debugger reset too. The tick is SysTick, so no compare
	// pin is spent on it; USART1 is outside the pin table.
	"stm32h573i-dk": {
		resetCause: tfw.ResetUnknown,
		ledPort:    1, ledBit: 9, ledPWM: tfw.PWMNone, // LD1, PI9
		analog: 6,                                                // A0, PB0
		adcPin: 6, adcChannel: 9, adcPort: true, adcAnalog: true, // INP9
		adcOnly: 0,
		pwmPin:  4, tickPin: -1, noPWMPin: 12, // D6 TIM5_CH1; D3
		ledPin: 0, txPin: -1, timerPin: 1, // LD2
		pulsePin: 5, tonePin: 12, // D5, idle; D3 TIM3
		// boards/stm32h573i-dk/board_profile.h builds TFW_FEATURE_SPI 0: no
		// SPI bus, so no select.
		spiSelect: -1,
		pwmHz:     1000, // TFW_H5_PWM_HZ
	},
	// boards/nucleo-h563zi/board.c: three pins, the user LEDs LD1 (PB0), LD2
	// (PF4) and LD3 (PG4). No ADC, no PWM, and USART3 is outside the pin
	// table. The reset cause is the STM32H573I-DK's. The PWM, analog, tone and
	// pulse rows are not in this board's list, so their pin fields are never
	// read.
	"nucleo-h563zi": {
		resetCause: tfw.ResetUnknown,
		ledPort:    0, ledBit: 0, ledPWM: tfw.PWMNone, // LD1, PB0
		ledPin: 0, txPin: -1, timerPin: 1, tickPin: -1, // LD2
		spiSelect: -1, // board_profile.h builds TFW_FEATURE_SPI 0
	},
	// The MPS2 boards QEMU models (boards/mps2-an505/board.c and
	// boards/mps2-an500/board.c, the same table): three pins, user LEDs 0 and
	// 1 on the FPGA I/O block's port 0, outputs only, and pin 2 the shield 0
	// SPI select (MISC, port 1 bit 8), no flags; no ADC, no PWM, and the
	// UART outside the pin table. QEMU's system_reset leaves no reset mark
	// behind, so the HAL reads power-on (src/hal/cortex-m/hal_early.c). The
	// analog, PWM, EEPROM, bus and pulse rows find their families absent from
	// CAPS and fail (requireFeature), so the QEMU run leaves them out; their
	// pin fields here are never read.
	"mps2-an505": {
		resetCause: tfw.ResetPowerOn,
		ledPort:    0, ledBit: 0, ledPWM: tfw.PWMNone, // LED0
		ledPin: 0, txPin: -1, timerPin: 1, // LED1
		// The table's pin 2, shield 0's SPI select (MISC port 1 bit 8): the
		// one select the SPI=1 image's HAL accepts.
		spiSelect: 2,
	},
	"mps2-an500": {
		resetCause: tfw.ResetPowerOn,
		ledPort:    0, ledBit: 0, ledPWM: tfw.PWMNone, // LED0
		ledPin: 0, txPin: -1, timerPin: 1, // LED1
		// The table's pin 2, shield 0's SPI select (MISC port 1 bit 8): the
		// one select the SPI=1 image's HAL accepts.
		spiSelect: 2,
	},
	// boards/esp32p4-poe/board.c: no LED on the header, so the plain GPIO32
	// (pin 11, port 1 bit 0) stands in; GPIO20 is ADC1 channel 4 and a
	// digital pin; the console UART is outside the table. Reached over
	// PORT=tcp:, so no reset: the cause is the last boot's, power-on after a
	// power cycle or the EN button, software after a RESET command
	// (src/hal/esp32/hal_sys.c). A watchdog or panic boot is not healthy.
	"esp32p4-poe": {
		resetCause: tfw.ResetPowerOn,
		heldCauses: []tfw.ResetCause{tfw.ResetPowerOn, tfw.ResetExternal, tfw.ResetSoftware},
		ledPort:    1, ledBit: 0, ledPWM: tfw.PWMNone, // GPIO32
		analog: 7, // GPIO20
		adcPin: 7, adcChannel: 4, adcPort: true,
		adcOnly: 0,
		// The tick is the system timer, not an LEDC channel: no PWM pin is
		// spent on it. Pin 9 here is GPIO22, an ADC input with no LEDC.
		tickPin: -1, noPWMPin: 11, // GPIO32
		pwmPin: 0,                                        // GPIO2, LEDC0
		ledPin: 11, noLED: true, txPin: -1, timerPin: 12, // GPIO33
		pulsePin: 9, tonePin: 4, // GPIO22, idle; GPIO6, the first pin with no LEDC channel
		// boards/esp32p4-poe/board.c "12  GPIO33": plain digital, not the
		// LED stand-in (11, GPIO32) and not the bus's own GPIO46/47/48 (13-15).
		// src/hal/esp32/hal_bus.c drives any GPIO as the select.
		spiSelect: 12,
		pwmHz:     1000, // PWM_HZ
	},
	// boards/frdm-mcxn947/board.c's 9-pin table: the RGB LED (pins 0-2, lit
	// low), SW2 and SW3 (3, 4), A2-A4 (5-7) on LPADC0, the tone's P3_19 (8).
	// Pin 0, LED_RED P0_10, is also the one PWM pin, CTIMER0 match 0, which
	// nothing else holds: the tick is SysTick, so no compare pin is spent on
	// it. LPUART4 (P1_8, P1_9) is outside the pin table, and SPI is off
	// (board_profile.h). The reset cause is CMC0's SRS (src/hal/cortex-m/
	// mcxn94x/soc_reset.c): a debugger's reset, which `make flash` ends with,
	// and a reset request the firmware did not make decode to unknown.
	"frdm-mcxn947": {
		resetCause: tfw.ResetUnknown,
		ledPort:    0, ledBit: 10, ledPWM: tfw.PWMAvailable, // LED_RED, P0_10, CT0_MAT0
		analog: 6,                                // A3, P0_22
		adcPin: 6, adcChannel: 14, adcPort: true, // LPADC0 channel 14, side A
		adcOnly: 0,                           // every ADC pin is also digital
		pwmPin:  0, tickPin: -1, noPWMPin: 1, // CT0_MAT0; LED_GREEN, no CTIMER match
		ledPin: 0, txPin: -1, timerPin: 2, // LED_BLUE, P1_2
		pulsePin: 4, tonePin: 8, // SW3, P0_6, released; TFW_TONE_PIN, P3_19
		// board_profile.h builds TFW_FEATURE_SPI 0: no SPI bus, so no select.
		spiSelect: -1,
		// TFW_MCXN_CTIMER_PWM_HZ is 1000 (src/hal/cortex-m/mcxn94x/
		// ctimer_pwm.h), but a capture on P0_10 is not proven to read the
		// match output: the row does not time the pin until a board run does.
		pwmHz: 0,
	},
}

// The Pin and PWM rows take their PWM pin from the board's facts (#547):
// every board whose row list runs either row has facts, and where its image
// has PWM, its PWM pin is none of the pins those rows expect to refuse a duty
// or to be an ADC input.
// The AVR boards keep pin 9; the ESP32-P4's pin 9 is an ADC input, so its
// row drives LEDC0; the STM32H573I-DK's pin 9 is analog only, so D6 on TIM5.
func TestPinAndPWMRowsUseTheBoardsPWMPin(t *testing.T) {
	want := map[string]uint8{"atmega328p": 9, "atmega2560": 9, "esp32p4-poe": 0, "stm32h573i-dk": 4, "frdm-mcxn947": 0}
	for board, img := range boardImages {
		run := boardRun(t, board, false)
		if !run.MatchString("TestFirmwarePWM") && !run.MatchString("TestFirmwarePin") {
			continue
		}
		b, ok := peerBoards[board]
		if !ok {
			t.Errorf("%s runs the Pin or PWM row and has no pin facts in peerBoards", board)
			continue
		}
		if img.caps&tfw.FeaturePWM == 0 {
			continue // the Pin row asks for a PWM pin only of an image with PWM
		}
		if pin, ok := want[board]; !ok {
			t.Errorf("%s: no expected PWM pin in this test", board)
		} else if b.pwmPin != pin {
			t.Errorf("%s: PWM pin %d, want %d", board, b.pwmPin, pin)
		}
		if b.pwmPin == b.noPWMPin || int(b.pwmPin) == b.tickPin {
			t.Errorf("%s: PWM pin %d is a pin the PWM row expects to refuse a duty", board, b.pwmPin)
		}
		if b.pwmPin == b.adcPin || b.pwmPin == b.analog {
			t.Errorf("%s: PWM pin %d is the board's ADC pin", board, b.pwmPin)
		}
	}
}

// ledPinFlags is what the Pin row expects of the board's ledPin: digital and
// LED on a board with an LED; on one without (noLED), digital and not LED,
// the pin's own flags in board.c.
func ledPinFlags(b peerBoard) (want, absent tfw.PinFlags) {
	if b.noLED {
		return tfw.PinDigital, tfw.PinLED
	}
	return tfw.PinDigital | tfw.PinLED, 0
}

// TestPinRowExpectsAnLEDOnlyWhereTheBoardHasOne: the ESP32-P4 has no LED, so
// its Pin row asserts pin 11 plain digital (boards/esp32p4-poe/board.c gives
// it TFW_PIN_DIGITAL alone); the AVR and MPS2 boards keep digital and LED.
func TestPinRowExpectsAnLEDOnlyWhereTheBoardHasOne(t *testing.T) {
	for board, b := range peerBoards {
		want, absent := ledPinFlags(b)
		if board == "esp32p4-poe" {
			if want != tfw.PinDigital || absent != tfw.PinLED {
				t.Errorf("%s: pin %d expects %s without %s, want digital without led", board, b.ledPin, want, absent)
			}
			continue
		}
		if want != tfw.PinDigital|tfw.PinLED || absent != 0 {
			t.Errorf("%s: pin %d expects %s, want digital and led", board, b.ledPin, want)
		}
	}
	if !boardRun(t, "esp32p4-poe", false).MatchString("TestFirmwarePin") {
		t.Error("esp32p4-poe: the Pin row is not run")
	}
}

// TestSysRowCausesFollowTheTargetsReset drives causes, the selection
// TestFirmwareSys hands sysRow. Start resets a simulator or a serial board,
// so the cause is the board's resetCause; a TCP wire finds the board running
// after whatever restart it last had, a software one among them, so there
// the row takes the board's heldCauses.
func TestSysRowCausesFollowTheTargetsReset(t *testing.T) {
	p4 := peerBoards["esp32p4-poe"]
	tcp := peer.Target{Board: "esp32p4-poe", Port: peer.TCPPrefix + "<board>:21574"}
	if tcp.Resets() {
		t.Fatal("esp32p4-poe over TCP: Start resets the board")
	}
	held := p4.causes(tcp.Resets())
	for _, c := range []tfw.ResetCause{tfw.ResetSoftware, tfw.ResetPowerOn} {
		if !slices.Contains(held, c) {
			t.Errorf("esp32p4-poe over TCP: a %v restart fails the Sys row (accepts %v)", c, held)
		}
	}
	for _, c := range []tfw.ResetCause{tfw.ResetWatchdog, tfw.ResetPanic} {
		if slices.Contains(held, c) {
			t.Errorf("esp32p4-poe over TCP: a %v restart passes the Sys row", c)
		}
	}

	serial := peer.Target{Board: "atmega2560", Port: "serial"}
	if !serial.Resets() {
		t.Fatal("atmega2560 on serial: Start does not reset the board")
	}
	mega := peerBoards["atmega2560"]
	if got, want := mega.causes(serial.Resets()), []tfw.ResetCause{mega.resetCause}; !slices.Equal(got, want) {
		t.Errorf("atmega2560 reset by Start: the Sys row accepts %v, want %v", got, want)
	}

	for board, b := range peerBoards {
		if b.heldCauses != nil {
			continue
		}
		if got, want := b.causes(false), b.causes(true); !slices.Equal(got, want) {
			t.Errorf("%s, always reset: found running it accepts %v, reset %v", board, got, want)
		}
	}
}

// TestToneRowUsesTheBoardsTonePin: each board that runs the tone row has its
// TFW_TONE_PIN in its pin facts (boards/<board>/board_profile.h), and that pin
// is not the PWM pin the row expects TONE to refuse.
func TestToneRowUsesTheBoardsTonePin(t *testing.T) {
	want := map[string]uint8{"atmega328p": 11, "atmega2560": 10, "esp32p4-poe": 4, "stm32h573i-dk": 12, "frdm-mcxn947": 8}
	for board := range boardImages {
		if !boardRun(t, board, false).MatchString("TestFirmwareTone") {
			continue
		}
		b, ok := peerBoards[board]
		if !ok {
			t.Errorf("%s runs the tone row and has no pin facts in peerBoards", board)
			continue
		}
		if pin, ok := want[board]; !ok {
			t.Errorf("%s: no expected tone pin in this test", board)
		} else if b.tonePin != pin {
			t.Errorf("%s: tone pin %d, want %d", board, b.tonePin, pin)
		}
		if b.tonePin == b.pwmPin {
			t.Errorf("%s: tone pin %d is the PWM pin the tone row expects to be refused", board, b.tonePin)
		}
	}
}

// toneFrequency is the frequency a capture's half periods give. The first
// interval runs from the capture seeing its start level, not from an edge, so
// it is dropped, and so is the last when it would leave half a period over.
func toneFrequency(edgesUS []uint16) (float64, error) {
	if len(edgesUS) < 3 {
		return 0, fmt.Errorf("%d edges: no whole period left to time", len(edgesUS))
	}
	halves := edgesUS[1:]
	if len(halves)%2 != 0 {
		halves = halves[:len(halves)-1]
	}
	var sum uint64
	for _, h := range halves {
		sum += uint64(h)
	}
	if sum == 0 {
		return 0, fmt.Errorf("%d half periods summing to 0 us", len(halves))
	}
	return float64(len(halves)/2) * 1e6 / float64(sum), nil
}

// TestToneFrequencyTimesWholePeriods: the first interval, which starts at no
// edge, and an odd half period left over are not timed.
func TestToneFrequencyTimesWholePeriods(t *testing.T) {
	for _, c := range []struct {
		edges []uint16
		want  float64
	}{
		{[]uint16{123, 500, 500, 500, 500, 999}, 1000},
		{[]uint16{7, 250, 250, 250}, 2000},
		{[]uint16{0, 490, 510}, 1000},
	} {
		got, err := toneFrequency(c.edges)
		if err != nil || math.Abs(got-c.want) > 0.001 {
			t.Errorf("toneFrequency(%v) = %v, %v; want %v", c.edges, got, err, c.want)
		}
	}
	for _, edges := range [][]uint16{nil, {500}, {500, 500}, {1, 0, 0}} {
		if _, err := toneFrequency(edges); err == nil {
			t.Errorf("toneFrequency(%v): no error", edges)
		}
	}
}
