# ADR: a purpose-built ATECC608 driver, not CryptoAuthLib

> **Status: NORMATIVE** · Scope: `src/crypto/atecc608a/`, the secure-element tier · Last verified: 2027-01-02
> Conflicts with this document are defects. Fix them here first.

Decision status: ACCEPTED, implemented by `src/crypto/atecc608a/`.

## The question

Whether the firmware links Microchip's CryptoAuthLib to drive the secure
element, or carries its own driver.

## Decision

The firmware carries a minimal driver with only the commands it uses.
CryptoAuthLib is neither linked nor vendored.

The decision covers the ATECC608C that the boards take: it runs the ATECC608A's
command set (Microchip AN5078, DS00005078). The driver's execution times are
CryptoAuthLib's ATECC608 values (`lib/calib/calib_execution.c`), taken as data.
None of its code is linked.

The library facts below are of CryptoAuthLib v3.8.0, commit
`d49c7d578efb09d4a498d5ab86839d4c17812f15`
(<https://github.com/MicrochipTech/cryptoauthlib>).

## Reason 1: the licence

This reason decides alone. CryptoAuthLib's `license.txt` opens:

> Subject to your compliance with these terms, you may use the Microchip
> Software and any derivatives **exclusively with Microchip products**.

That restricts the field of use, and it follows the code into derivatives.
This project is offered under AGPL-3.0-or-later or a commercial licence. AGPL
§7 permits no further restriction on the rights it grants, and a recipient may
run the firmware on any maker's part. A distributed image that links
CryptoAuthLib would break one licence or the other.

The attribution and warranty terms are not the obstacle. A subset of the
library carries the same clause, and no build flag removes it.

## Reason 2: the size

Measured with avr-gcc 14.2.0, `-mmcu=atmega328p -Os`, `.text` only:

| Part of CryptoAuthLib | Bytes |
|---|---|
| the command layer, 16 files | 12 475 |
| of which every command needs `atca_iface.c` (1 171), `calib_command.c` (1 132), `calib_execution.c` (990) and `calib_basic.c` (936) | 4 229 |
| of which `calib_write.c` | 2 700 |
| of which `calib_read.c` | 2 584 |

The 12 475 bytes are an upper bound, since `--gc-sections` drops what nothing
calls. They hold no HAL, no `atcacert` and no software SHA. The ATmega328P's
whole flash budget is 28 672 bytes (`FLASH_BUDGET` in
`boards/atmega328p/profile.mk`).

To measure again: generate `atca_config.h` from `lib/atca_config.h.in`, compile
the `calib_*` files and `atca_iface.c`, and run `avr-size -t`.

## Reason 3: no AVR HAL

CryptoAuthLib's tree has no AVR HAL. Its `lib/hal/README.md` sends 8-bit and
16-bit parts to the MPLAB Code Configurator, a code generator. The I2C
transport, the wake pulse and the timing would be this project's work either
way. What the library would add is the command framing and the CRC, which are
one packet layout and one CRC-16.

## What the driver carries

| Command | Use |
|---|---|
| `Wake`, `Sleep` | a zero byte to address 0x00 at 100 kHz holds SDA low past the 60 µs the part needs, then tWHI; no bit-banging |
| `Read` | the configuration zone, the serial number, the lock state |
| `Write` | provisioning only, behind `tfwprov --commit` |
| `Lock` | provisioning only; irreversible |
| `Nonce`, `GenKey`, `Sign` | the DeviceID key, made inside the element, and the attestation signature |
| `SHA` | HMAC mode: CDI = HMAC(UDS, H(firmware)), the UDS never leaving the element. SHA-256 mode: the hash of an element-tier `tfw-boot` |
| `Verify` | an image's signature against the public key in the element's slot, and an operator's against the key sent with the command |
| `Info` | the revision probe that shows the element is present |
| `Random` | the entropy source of DICE Hardware Requirements §6.2.4.1(6) |
| `Counter` | the monotonic boot count and the anti-rollback floor |

`PrivWrite` is never sent, and the header has no opcode for it.

## Consequences

- No copy of CryptoAuthLib enters the tree, not even a subset.
- There is one driver, and no switch between two.
- The framing, the CRC and the timing are this project's to maintain and test.
- The driver is chosen for its licence and its size. The decision makes no
  claim that it is more correct than Microchip's.
