### Fixed

- **The i.MX 95 M7's SCMI doorbell waits for its earlier request to be taken
  and refuses a doorbell the MU lacks** (#50). A ring whose earlier request the
  System Manager has not yet taken now times out with nothing written, instead
  of writing a message no interrupt announces; a doorbell past the MU's four
  is refused. The GCR offset and the M7's MU are now cited to the i.MX 95
  reference manual. Tests now pin the wait: a ring taken after several polls
  is sent once, and the wait gives up after exactly 100000 GCR reads.
