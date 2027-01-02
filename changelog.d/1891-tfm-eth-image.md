### Added

- **`make tfm-secure` builds the STM32H573I-DK's Ethernet image for TF-M**
  (#1891). After TF-M, `make tfm-secure` and `make tfm-secure-dev` check in
  TF-M's source that the Non-secure side has what the board's `TFM_NS_NEEDS`
  names, then build, size-check and sign each of its `TFM_NS_ROWS`, for this
  kit `ETH_MAC=1`, in `TFM_WORK/tfw-ns-<row>`. A need that is not granted or a
  row over its budget fails the target. The image `make tfm-ns-image` leaves
  for the bench is not touched, and a board that names no row builds none. No
  board has run the Ethernet image.
