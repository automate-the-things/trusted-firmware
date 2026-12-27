### Added

- **The i.MX 95 enclave verification service's refusal tests** (#50,
  `src/hal/cortex-m/imx95/ele_mu.c`): a verification open answered short, as
  another command or never leaves the caller's handle as it was; a
  verification close answered long or as another command is a size or command
  error, not a handle error; and a verify on a key type other than NIST is
  refused unsent, pinned by host tests as the signature service's are.
