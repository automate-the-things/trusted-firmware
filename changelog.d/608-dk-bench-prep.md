### Added

- **`make tfm-image-set` and `make tfm-flash` for the STM32H573I-DK** (#608
  slice 9). `tfm-image-set` gathers BL2 and the secure image of the TF-M build
  with the signed non-secure firmware (`TFM_NS_IMAGE`), reads their addresses
  from the build's `flash_layout.h` (`scripts/tfm-flash-layout.sh`) and lists
  their SHA-256. `tfm-flash` writes the three through STM32CubeProgrammer and
  reads each back; it refuses without a whole board record, when the record's
  option bytes do not show TZEN on, or when the set is not one build. It writes
  no option byte, RDP, watermark, OTP or key. `scripts/test_tfm_flash_mk.py`
  runs both against a stub programmer.
- **The TF-M wire test** (#608 slice 9). `xkms/e2e/tfm_wire_test.go` asks the
  board for `ATTEST`, `ATTEST_CERT` and `ATTEST_CSR` and enrols it with
  go-xkms as development evidence; `make hw-test BOARD=stm32h573i-dk HW_TFM=1
  DEVICEID=<hex X||Y> APP_REFERENCE=<hex 32 bytes>`
  runs it, and it skips on a host.
- **docs/boards/stm32h573i-dk.md, "TF-M bench run (slice 9)"**: the order of
  the run, with TZEN and the watermark as the owner's step only (CA 583).
