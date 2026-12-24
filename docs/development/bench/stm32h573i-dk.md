# Bench board: ST STM32H573I-DK (STM32H573IIK3Q, row #608 slice 9)

> **Status: REFERENCE** · Last verified: 2026-12-23

The read-only factory record of the bench STM32H573I-DK, taken before the
board's first write. A development board
may be erased and programmed, and the STM32H5's TZEN and secure-watermark
option bytes may be set and regressed; no RDP level 2, WRP, HDP, OTP, product
state change or boot lock. The record files stay on the bench host; their
SHA-256 sum is at the end. No probe serial, device UID, host, port or MAC is
written here.

Nothing was written while the record was taken: `make board-record` reads the
option bytes as registers and then the whole flash.

## How it was read

```
pip install pyocd                    # into a venv outside the tree
pyocd pack install stm32h573iitx     # Keil.STM32H5xx_DFP 2.3.1
make board-record BOARD=stm32h573i-dk CM_FLASH_TOOL=pyocd CM_PROBE_SERIAL=<probe>
```

The board's default tool is STM32CubeProgrammer (`-ob displ`). A lane has no
CubeProgrammer, so the record was taken with pyOCD. pyOCD reads the FLASH
registers that hold the option bytes' current values (RM0481 `FLASH_*_CUR`,
non-secure FLASH base 0x40022000; the offsets come from the DFP's
`STM32H573.svd`). `CM_PYOCD_OB_REGS` and `CM_PYOCD_OB_BYTES` in
`boards/stm32h573i-dk/profile.mk` list them. The record's `.extra.txt` has one
`NAME : 0xVALUE` line each, plus `TZEN` and `PRODUCT_STATE`, which is the form
`make tfm-flash`'s TZEN guard reads.

## Factory state

| | |
|---|---|
| Probe | on-board STLINK-V3E (USB 0483:374e), with its virtual COM port |
| Target | pyOCD `stm32h573iitx`, halted only for the flash read |
| Product state | `OPTSR_CUR` 0x2d30edf8: PRODUCT_STATE 0xED, Open |
| TrustZone | `OPTSR2_CUR` 0xc300017c: TZEN 0xC3, off (factory) |
| Secure watermarks | `SECWM1R_CUR` and `SECWM2R_CUR` 0x007f0000: start 0, end 0x7F on both banks (the reset values; with TZEN off they do nothing) |
| Write protection | `WRP1R_CUR` and `WRP2R_CUR` 0xffffffff: no sector protected |
| HDP | `HDP1R_CUR` and `HDP2R_CUR` 0x00000001: start 1 above end 0, disabled |
| Boot address | `NSBOOTR_CUR` 0x080000c3: NSBOOTADD 0x08000000, NSBOOT_LOCK 0xC3 (unlocked); `SECBOOTR_CUR` 0 |
| OTP | `OTPBLR_CUR` 0: no OTP block locked |
| Flash | ST's demonstration firmware: 2 MiB read, 349254 bytes erased (0xFF), the last programmed 4 KiB page at offset 0x1FF000 |

## Record

| File | SHA-256 |
|---|---|
| `stm32h573i-dk-<probe>-20261209T*.flash.bin` (2097152 bytes from 0x08000000) | `a838f39687790f03cf1cba75c6477ec074ff2f83544773baab2fb33b0a22bf9c` |

To put the board back, follow ST's level-1 regression (RM0481, product state
Regression). It erases the flash and turns TZEN back to 0xC3. Then run `make
board-restore BOARD=stm32h573i-dk CM_FLASH_TOOL=pyocd
BOARD_RESTORE_IMAGE=<record> CM_PROBE_SERIAL=<probe>`, which writes the
record's 2 MiB back.
