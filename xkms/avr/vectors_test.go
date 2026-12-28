// Copyright (c) 2026 Jeremy Hahn
// Copyright (c) 2026 Automate The Things, LLC
//
// This file is part of go-xkms.
//
// go-xkms is dual-licensed:
//
// 1. GNU Affero General Public License v3.0 (AGPL-3.0)
//    See LICENSE file or visit https://www.gnu.org/licenses/agpl-3.0.html
//
// 2. Commercial License
//    Contact licensing@automatethethings.com for commercial licensing options.

package avr

// The alias certificate a real device emits, frozen.
//
// Mirrored from trusted-firmware's testdata/uccs_vectors.h, where it is a
// LITERAL and not a value computed from the firmware that produces it. It was
// made once by an independent encoder, checked against OpenSSL and Python
// `cryptography`, and pinned: the signature is a real ECDSA signature that
// verifies over the parser's own TBS bytes, and the subject key is a real point
// on P-256.
//
// A FAILURE HERE IS A WIRE BREAK, NOT A TEST TO UPDATE. These are the bytes
// every already-provisioned device puts on the wire, and this package is a
// verifier of them. If this stops parsing, either the profile changed under a
// fleet that cannot be recalled, or this package broke -- and both are worth
// stopping for.
//
// It is mirrored rather than imported because the SDK does not export it: the
// vector lives beside the firmware's own contract file, not in the Go module.
// That makes this a second copy, which is a cost accepted deliberately. Both
// copies are written by avr/internal/vecgen, which encodes the certificate
// independently of the firmware's template, and its TestHeaderIsCurrent fails
// when either drifts from what it writes.
const (
	// vecAliasCertNonceHex is the enrolment challenge inside the vector: 00..1F,
	// THIRTY-TWO bytes. Not the evidence frame's sixteen; the two widths are
	// different on purpose and must not be merged.
	vecAliasCertNonceHex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"

	// vecAliasCertUeidHex is the ueid the claims set carries at CWT key 256,
	// with its leading 0x01 RAND type byte.
	vecAliasCertUeidHex = "01a1b2c3d4e5f60718293a4b5c6d7e8f90"

	// vecAliasCertHex is the whole certificate, 504 bytes of DER since #48
	// put the hardware root type in the non-critical DiceTcbInfo's
	// (2.23.133.5.4.1) vendorInfo beside its flags. avr/internal/vecgen
	// writes it with the header.
	vecAliasCertHex = "" +
		"308201f43082019ba00302010202084001020304050607300a06082a8648ce3d" +
		"0403023017311530130603550403130c7466772044657669636549443020170d" +
		"3230303130313030303030305a180f39393939313233313233353935395a3014" +
		"311230100603550403130974667720416c6961733059301306072a8648ce3d02" +
		"0106082a8648ce3d03010703420004798953e7e8134fdf3c139f63d3fbccc252" +
		"a28b6ca5059e618374a81231240f3fc83267aec725e18b66176c3685d1257201" +
		"a67033819585a22a296350159ae70ba381d13081ce301e060667810505040104" +
		"143012870100880d060b2b0601040181e5416518013081ab0606678105050406" +
		"0101ff04819d30819a048197a30a5820000102030405060708090a0b0c0d0e0f" +
		"101112131415161718191a1b1c1d1e1f1901005101a1b2c3d4e5f60718293a4b" +
		"5c6d7e8f9019011181821901025854a50050bcc710071a6653c1967ef0d3d5ed" +
		"e421016374667702a2181f6374667718210103a111a20782015820ba7816bf8f" +
		"01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad1818636170" +
		"700c00300a06082a8648ce3d040302034700304402202d6eed4a129054f070e6" +
		"4fba55bc853e8489b4249e4a6425c17a7d3d3be025d10220590b5ea127dc17f6" +
		"6c8f4375ab5cf15cc0ade4107610e447ab0463114a0ea078"
)
