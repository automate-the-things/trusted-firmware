### Changed

- **The OP-TEE vault TA's handles are unique by construction** (#1389). A
  handle is 8 random bytes followed by the instance's 64-bit serial, which
  only counts up, so a wiped handle is never reissued while the instance
  lives. A wipe frees the item's memory at once: the retired list is gone,
  so a client that stores and wipes in a loop no longer grows the TA's
  memory, and there is no cap on how many handles an instance draws.
