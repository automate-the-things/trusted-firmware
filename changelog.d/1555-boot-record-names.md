### Fixed

- **The boot-record reader refuses a slot that names nothing, whatever it is
  asked for** (#1555). `tfw_dice_boot_record_read` took the value of a slot
  without a name when the component asked for was empty. No image calls it yet.
