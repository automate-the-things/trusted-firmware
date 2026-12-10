### Added

- **The i.MX 95 enclave's get random message** (#1440).
  `tfw_ele_get_random_cmd` and `tfw_ele_get_random` in
  `src/hal/cortex-m/imx95/ele_mu.c` send GET_RANDOM (0xCD) on the caller's
  session: the enclave writes the bytes to the caller's buffer, and the reply
  is the header and the status. The layout is from the pinned
  imx-secure-enclave commit. Session 0 and a size of 0 are refused unsent. No
  application code calls it yet.
