### Fixed

- **The i.MX 95 M7's EdgeLock Enclave client refuses an open answered with
  handle 0** (#50). Session, key store, key management, signature and
  verification opens return their no-handle error and leave the caller's
  handle as it was, so the HSM intake no longer opens a new session every
  poll.
