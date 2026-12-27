### Added

- **The STM32H573I-DK's option bytes, read through pyOCD** (#608 slice 9, Refs #608): with `CM_FLASH_TOOL=pyocd` the board record reads the FLASH registers that hold the option bytes' current values and names TZEN and PRODUCT_STATE; the path reads only and writes no option byte.

### Changed

- **The STM32H573I-DK under `TFM_NS=1` links in TF-M's non-secure region** (#608 slice 9, Refs #608): `make tfm-ns-image BOARD=stm32h573i-dk` now lays the image out at the code and data regions it reads from the TF-M build (`TFM_NS_CODE_START`, `TFM_NS_CODE_SIZE`, `TFM_NS_DATA_START`, `TFM_NS_DATA_SIZE`), and a `TFM_NS=1` build without all four is refused, as on mps2-an505. The platform block moves out of TF-M's non-secure primary slot to 0x081FC000, in the slot-free non-secure data at the end of bank 2. New host tests `test_stm32h5_map_ns` and `test_stm32h5_map_s` check that the regions stay in TF-M's non-secure flash without overlapping; the `TFM_NS=0` map is unchanged.
