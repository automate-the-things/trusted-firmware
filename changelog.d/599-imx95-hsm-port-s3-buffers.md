### Added

- **The i.MX95 HSM port's S3 buffers are tested on refusal and at the
  report's length** (#599). `test/unit/test_imx95_hsm_port.c` asks for a
  measurement and an attestation with no MU or no attestation id:
  unsupported, nothing sent, and the caller's buffer as it was; and attests
  into a buffer longer than the enclave's report: a field past the report is
  not a match (`src/hal/cortex-m/imx95/hsm_port.c`). Test only; the port is
  unchanged.
