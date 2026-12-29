### Added

- **`scripts/tfm-ns-needs.py` says what TF-M leaves the Non-secure image**
  (#1891). It reads the STM32H573I-DK platform's own source and prints a line
  for each thing the Ethernet transport needs: the MAC, its nine pins, the
  clock enables, `SBS_PMCR`, the data region and the RNG. It stops with the
  need's name when the Secure side keeps one or the source states it in a form
  the script does not know. The pinned TF-M grants all of them but the RNG, and
  leaves the buses at 240 MHz.
