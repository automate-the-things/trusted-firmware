### Fixed

- **`lint-no-vtable` reads the parentheses after a unary `&` as grouping**
  (#1754). `.read = &(tfw_hal_gpio_read)` passed as if it were a call's
  argument and is now refused. A call through a dereferenced name,
  `status = (*tfw_hal_gpio_read)(pin, out)`, is no longer refused; after a
  comma or at the start of a macro body, where it may declare a pointer, it
  still is.
- **`make uecc-avr-vectors-run` rebuilds its images when a header they include
  changes** (#1754). An edit of `src/crypto/p256_scalar.h` alone ran the old
  image; each image now has a dependency file the compiler writes.
- **`tfwprov`'s record tests expect what each platform does** (#1754): on
  Windows no directory is synced, and the record's mode reads 666.
- The Ethernet allow-list's comment says which images answer `OTA_AUTH` and
  `OTA_CONFIRM` (#1754): a `BOOT_AB=1` image without the stager does.
