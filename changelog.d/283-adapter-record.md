### Added

- **The xkms adapter reads the security-event record beside the alias chain**
  (#283). When the verified claims set carries the record's Detached
  Submodule Digest (`submods` `"a6"`), `AttestKey` reads the record over
  `HSM_RECORD_READ` under the same hold of the wire as `ATTEST_CERT`, checks
  its go-xkms Claims-Set against that digest in constant time and returns it
  as `Attestation.SecurityEvents`. A record that moved under the read is
  retaken once with its certificate; a second mismatch refuses with
  `ErrSecurityEventMismatch`. A version-1 device gets no record read and a nil
  field.
