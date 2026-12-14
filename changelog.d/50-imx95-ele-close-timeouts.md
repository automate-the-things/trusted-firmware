### Added

- **The i.MX 95 enclave signature and verification close timeout tests** (#50,
  `src/hal/cortex-m/imx95/ele_mu.c`): a signature generation or verification
  close the enclave never answers is sent in full and reported as a timeout,
  not as a handle the enclave refused, pinned by host tests as the session,
  key store and key management closes are.
