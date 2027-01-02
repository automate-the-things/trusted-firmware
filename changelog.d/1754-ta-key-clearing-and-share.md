### Fixed

- **`make optee-run` refuses an `OPTEE_SHARE` inside the OP-TEE stack's own
  directory** (Refs #1754). A rebuild for another stack key removes that
  directory, and a caller's share in it went too. The refusal comes before the
  build and sees through a relative path and a symbolic link.

### Changed

- **A test holds the blob key's input cleared** (Refs #1754). The session mock
  records where the TA-unique key was written, and `test_optee_ta` fails when
  `tfw_blob_key` returns, on success or failure, without clearing it.
