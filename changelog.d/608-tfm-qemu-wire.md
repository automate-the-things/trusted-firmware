### Added

- **Our firmware answers the wire suite as TF-M's non-secure image on QEMU
  mps2-an521** (#608 slice 9e). `make integration-test-tfm-wire BOARD=mps2-an505
  TFM_WORK=...` boots BL2, the secure image with the DICE partition and the
  image `make tfm-ns-image` signs, then runs the tfwctl wire suite's CAPS,
  `ATTEST`, `ATTEST_CERT` and `ATTEST_CSR` rows over QEMU's UART pty, every
  signature checked against the development DeviceID key the host derives
  (`make tfm-smoke-expected`). The rows it leaves out are named with their
  reasons in `test/integration/cortex-m/qemu_tfm_wire_test.sh`; the tfm-secure
  CI job runs it after the DICE smoke. `scripts/test_qemu_tfm_wire_args.py`
  tests the script with a stub QEMU.

### Fixed

- **A `TFM_NS=1` image reports and dispatches `ATTEST_CERT` and `ATTEST_CSR`**
  (#608 slice 9e). The TF-M client answers both, but under `CRYPTO=soft`
  neither was in the command table or in CAPS.
- **The DICE partition's development build signs at the TrustZone tier**
  (#608 slice 9e). Its evidence carried the software tier's AlgID (0x11)
  while the non-secure image's CAPS reported trustzone; the AlgID and the
  alias certificate now name the tier CAPS names.
