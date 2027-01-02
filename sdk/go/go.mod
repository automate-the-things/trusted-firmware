// trusted-firmware/sdk/go -- the host side of the AVR wire protocol.
//
// A Layer 0 library. go-trusted-platform and this repository's xkms adapter
// module import it, and both sit above it, so it requires no module of the
// stack (make sdk-verify).
//
// It transports attestation evidence and never holds a private key. Holding
// one would need go-enclave's locked memory, and the module would no longer
// be free of in-house dependencies.
module github.com/jeremyhahn/trusted-firmware/sdk/go

go 1.27.5

require (
	github.com/stretchr/testify v1.12.1
	go.bug.st/serial v1.8.0
)

require (
	go.yaml.in/yaml/v3 v3.0.6 // indirect
	golang.org/x/sys v0.51.0 // indirect
)
