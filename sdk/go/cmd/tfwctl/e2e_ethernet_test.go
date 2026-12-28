// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

//go:build tfwsim

package main

import (
	"bytes"
	"crypto/ecdsa"
	"crypto/rand"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"fmt"
	"io"
	"net"
	"net/netip"
	"os"
	"testing"
	"time"

	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"

	"github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/jeremyhahn/trusted-firmware/sdk/go/internal/peer"
	"github.com/jeremyhahn/trusted-firmware/sdk/go/internal/simproc"
	"github.com/jeremyhahn/trusted-firmware/sdk/go/internal/vectors"
	"github.com/jeremyhahn/trusted-firmware/sdk/go/tfwsim"
)

// Issue #55, end to end: the firmware's own link and allow-list dial the
// address tfwctl listens on, and tfwctl accepts it exactly as it does a W5100
// or W5500 on the bench.
//
// The TestEthernet* rows reach the device through the transport seam,
// internal/peer, as the TestFirmware* rows do: tfwsim -- the firmware compiled
// for the host -- when no port is set, and under `make hw-test HW_ETH=` the board
// on TFW_HW_PORT, whose network block dials TFW_HW_ETH. One row is the
// cross-implementation check in CI and the bench check on a board.
//
// What the CLI cannot send is pinned in C instead: a raw AUTH_RESPONSE over
// Ethernet by test/unit/test_link_eth.c
// test_ethernet_admits_the_enrolment_attestation_and_ota_commands_and_nothing_else
// and test_every_id_off_the_list_is_answered_unknown_over_ethernet, and an
// END before the declared length by test/unit/test_ota_stage.c
// test_write_past_the_end_is_refused.

// deviceWait bounds how long tfwctl waits for the device to dial, as
// --timeout does on the command line. A board dials once its bootloader has
// handed over and its link is up.
const deviceWait = 30 * time.Second

// ethPeer is one device's two links: serial, which carries everything, and
// the TCP connection tfwctl accepted, which carries only the allow-list.
type ethPeer struct {
	serialPeer
	eth      *tfw.Device
	endpoint netip.AddrPort // what the device's network block dials
}

// startEthernet listens where the seam says, starts the device through the
// seam, and accepts the device's dial. The simulator is the element tier with
// the test identity and a network block naming the loopback port listened on;
// a board runs what was flashed, with the network block it was provisioned
// with, and ignores the simulator's flags.
func startEthernet(t *testing.T) ethPeer {
	t.Helper()
	target, err := peer.FromEnv()
	require.NoError(t, err)
	addr, err := target.Listen()
	require.NoError(t, err)
	a, err := net.ResolveTCPAddr("tcp", addr)
	require.NoError(t, err)
	l, err := net.ListenTCP("tcp", a)
	require.NoError(t, err)
	t.Cleanup(func() { _ = l.Close() })
	// The endpoint, not the listener: behind a published port the board
	// dials an address this host does not hold.
	endpoint, err := target.Endpoint(l.Addr().(*net.TCPAddr).AddrPort())
	require.NoError(t, err)

	// Listening comes first: a board dials as soon as Start has reset it.
	conn := peer.Start(t, simproc.Element, simEthernetArgs(t, endpoint)...)
	serial := tfw.New(conn, tfw.WithTimeout(10*time.Second))
	td, err := acceptDevice(l, deviceWait, tfw.WithTimeout(10*time.Second))
	require.NoError(t, err)
	t.Cleanup(func() { _ = td.Close() })
	return ethPeer{serialPeer: serialPeer{serial: serial, board: target.Hardware()}, eth: td.Device, endpoint: endpoint}
}

// simEthernetArgs are the simulator's flags: the element tier, provisioned,
// booting from an EEPROM holding the test platform block and a network block
// whose endpoint is the one listened on.
func simEthernetArgs(t *testing.T, endpoint netip.AddrPort) []string {
	t.Helper()
	cfg := tfw.NetConfig{
		MAC:      net.HardwareAddr{0x02, 0x00, 0x00, 0x00, 0x00, 0x01},
		IP:       netip.MustParseAddr("192.0.2.10"),
		Mask:     netip.MustParseAddr("255.255.255.0"),
		Gateway:  netip.MustParseAddr("192.0.2.1"),
		Endpoint: endpoint,
	}
	block, err := cfg.MarshalBinary()
	require.NoError(t, err)
	return append([]string{"--eth"}, elementArgs(t, nil, block)...)
}

// startEthernetWith is the simulator over Ethernet with the platform block
// given, the network block appended after it, and both of its links: serial
// and the TCP connection it dialled. The block's state bytes are the
// simulator's to boot from, so it runs only against tfwsim.
func startEthernetWith(t *testing.T, platform []byte) (serial, eth *tfw.Device) {
	t.Helper()
	return startEthernetOn(t, platform, nil, nil)
}

// startEthernetOperator is startEthernetWith over the test platform block with
// operator, the X || Y of a P-256 point, baked in; all zero is no operator.
func startEthernetOperator(t *testing.T, operator [tfw.OperatorPubkeyLen]byte,
	start func(args []string) *tfw.Device) (serial, eth *tfw.Device) {
	t.Helper()
	platform := tfw.BuildPlatformBlock(tfwsim.TestSerial, [tfw.PubkeyHashLen]byte{}, operator)
	return startEthernetOn(t, platform[:], start, nil)
}

// startEthernetOn is startEthernetWith with start, when not nil, running the
// simulator with the given arguments in place of the element image, and wrap,
// when not nil, standing between the accepted connection and its Device.
func startEthernetOn(t *testing.T, platform []byte,
	start func(args []string) *tfw.Device, wrap func(io.ReadWriter) io.ReadWriter) (serial, eth *tfw.Device) {
	t.Helper()
	if wrap == nil {
		serial, td, _ := startEthernetListen(t, platform, start)
		return serial, td.Device
	}
	serial, l := startEthernetBoot(t, platform, start)
	require.NoError(t, l.SetDeadline(time.Now().Add(deviceWait)))
	c, err := l.Accept()
	require.NoError(t, err)
	t.Cleanup(func() { _ = c.Close() })
	return serial, tfw.New(wrap(c), tfw.WithTimeout(10*time.Second), tfw.WithBootWait(0))
}

// startEthernetListen is startEthernetOn with the connection and the listener
// the board dials, for a test that closes the one and takes the next.
func startEthernetListen(t *testing.T, platform []byte,
	start func(args []string) *tfw.Device) (serial *tfw.Device, eth *tfw.TCPDevice, l *net.TCPListener) {
	t.Helper()
	serial, l = startEthernetBoot(t, platform, start)
	td, err := acceptDevice(l, deviceWait, tfw.WithTimeout(10*time.Second))
	require.NoError(t, err)
	t.Cleanup(func() { _ = td.Close() })
	return serial, td, l
}

// startEthernetBoot starts the simulator as startEthernetListen does and
// returns its serial Device and the listener its TCP link dials, not yet
// accepted.
func startEthernetBoot(t *testing.T, platform []byte,
	start func(args []string) *tfw.Device) (serial *tfw.Device, l *net.TCPListener) {
	t.Helper()
	l, err := net.ListenTCP("tcp", &net.TCPAddr{IP: net.IPv4(127, 0, 0, 1)})
	require.NoError(t, err)
	t.Cleanup(func() { _ = l.Close() })

	cfg := tfw.NetConfig{
		MAC:      net.HardwareAddr{0x02, 0x00, 0x00, 0x00, 0x00, 0x01},
		IP:       netip.MustParseAddr("192.0.2.10"),
		Mask:     netip.MustParseAddr("255.255.255.0"),
		Gateway:  netip.MustParseAddr("192.0.2.1"),
		Endpoint: l.Addr().(*net.TCPAddr).AddrPort(),
	}
	block, err := cfg.MarshalBinary()
	require.NoError(t, err)
	eep := writeFile(t, "eeprom.bin", eepromImage(platform, block))

	if start == nil {
		start = func(args []string) *tfw.Device { return tfwsim.StartElementWith(t, args) }
	}
	serial = start([]string{"--eth", "--eeprom-bin", eep,
		"--provision-element", "--image-hash", hex.EncodeToString(tfwsim.TestFWHash[:])})
	return serial, l
}

// stageImage builds a total-byte image whose last 128 bytes are a trailer
// declaring a body-byte image, version 3, with its SHA-256, per
// docs/ota/adr-ota-image-format-and-trust.md; between them is erased flash.
// Its board id is the simulator's, the ATmega328P's.
func stageImage(total, body int) []byte {
	return stageImageFor(total, body, tfw.BoardATmega328P)
}

// stageImageFor is stageImage for the board CAPS names: the stager refuses a
// trailer whose board id is not its own (src/core/ota_stage.c).
func stageImageFor(total, body int, board tfw.BoardID) []byte {
	if chip, ok := espChipID(board, os.Getenv(espTargetEnv)); ok {
		return espAppImage(total, body, board, chip) // esp_image_test.go (#562)
	}
	img := bytes.Repeat([]byte{0xFF}, total)
	for i := 0; i < body; i++ {
		img[i] = byte(i*7 + 3)
	}
	tr := img[total-128:]
	clear(tr)
	copy(tr, "TFIM")
	binary.LittleEndian.PutUint16(tr[4:], 1)
	tr[6] = byte(board)
	binary.LittleEndian.PutUint32(tr[8:], 3)
	binary.LittleEndian.PutUint32(tr[12:], uint32(body))
	sum := sha256.Sum256(img[:body])
	copy(tr[16:], sum[:])
	return img
}

type otaStatus struct {
	State    string `json:"state"`
	Received int    `json:"received"`
}

func cliOTAStatus(t *testing.T, dev *tfw.Device) otaStatus {
	t.Helper()
	var s otaStatus
	cliJSON(t, dev, &s, "ota-status")
	return s
}

func TestEthernetDeviceAnswersCapsOverTCP(t *testing.T) {
	p := startEthernet(t)
	c := cliCaps(t, p.eth)
	assert.Equal(t, p.tier(t), c.CryptoTier)
	assert.True(t, c.Has(tfw.FeatureAttest) && c.Has(tfw.FeatureAliasCert) && c.Has(tfw.FeatureAttestCSR),
		"features %#x lack the attestation commands", c.Features)
}

func TestEthernetDeviceAttestsOverTCP(t *testing.T) {
	p := startEthernet(t)
	nonce := attestNonce(0x5a)
	ev := cliAttest(t, p.eth, nonce)
	assert.Equal(t, nonce, ev[offNonce:offNonce+tfw.AttestNonceLen], "frame nonce")
	assert.Equal(t, p.serialNumber(t), ev[offDevice:offDevice+tfw.SerialLen], "DeviceID")
	assert.True(t, verifyFrame(p.deviceID(t), ev), "the evidence signature does not verify under the DeviceID key")
}

func TestEthernetDeviceIssuesItsAliasCertificateOverTCP(t *testing.T) {
	require.NoError(t, ethernetAliasCert(t, startEthernet(t), aliasNonce(0x40)))
}

// ethernetAliasCert asks p for nonce's certificate over TCP and says what is
// wrong with it.
func ethernetAliasCert(t *testing.T, p ethPeer, nonce []byte) error {
	t.Helper()
	cert := parseCert(t, cliAttestCert(t, p.eth, nonce))
	if _, err := certSubject(cert, p.tier(t), p.deviceID(t)); err != nil {
		return err
	}
	if got, _, _ := claimsOf(t, uccsOf(t, cert)); !bytes.Equal(got, nonce) {
		return fmt.Errorf("eat_nonce is %x, want %x", got, nonce)
	}
	return nil
}

func TestEthernetDeviceSignsTheCSRDigestOverTCP(t *testing.T) {
	assert.True(t, ethernetCSRVerifies(t, startEthernet(t)),
		"the signature does not verify under the certificate's subject key over the pinned digest")
}

// ethernetCSRVerifies reports whether the request p signs over TCP for
// b = 00 01 .. 1f is its certificate's subject key's, over the pinned digest.
func ethernetCSRVerifies(t *testing.T, p ethPeer) bool {
	t.Helper()
	b := aliasNonce(0)
	key := csrKey(t, p.serialPeer, p.eth, b)
	sig, err := cliCSR(t, p.eth, b)
	require.NoError(t, err)
	return csrVerifiesUnder(t, key, sig, p.criDigest(t))
}

// twoKeyPeer is a fake board of the TrustZone tier: its certificate names a
// per-boot alias key, issuer signs it, and requester signs the request. The
// simulator's one key is both, so only this peer tells the two apart. The
// keys are made here, and the row learns the DeviceID key and the request's
// digest as a board's run does, from the environment.
func twoKeyPeer(t *testing.T, deviceID, alias, issuer, requester *ecdsa.PrivateKey) ethPeer {
	t.Helper()
	point, err := deviceID.PublicKey.Bytes()
	require.NoError(t, err)
	digest := sha256.Sum256([]byte("certification request info"))
	t.Setenv(deviceIDEnv, hex.EncodeToString(point[1:]))
	t.Setenv(criDigestEnv, hex.EncodeToString(digest[:]))

	bench := &benchDevice{}
	dev := startFakeDevice(t, func(f tfw.Frame) (tfw.Status, []byte) {
		switch {
		case f.Cmd() == tfw.CmdAttestCert && len(f.Payload) == tfw.AliasNonceLen:
			uccs := bytes.Replace([]byte(vectors.AppEvWithUccs), aliasNonce(0), f.Payload, 1)
			bench.cert = aliasCertFor(uccs, &alias.PublicKey, issuer)
		case f.Cmd() == tfw.CmdAttestCSR:
			r, s, err := ecdsa.Sign(rand.Reader, requester, digest[:])
			if err != nil {
				return tfw.StatusErrCrypto, nil
			}
			sig := make([]byte, tfw.CSRSigLen)
			r.FillBytes(sig[:tfw.CSRSigLen/2])
			s.FillBytes(sig[tfw.CSRSigLen/2:])
			return tfw.StatusOK, sig
		}
		st, payload := bench.answer(f)
		if f.Cmd() == tfw.CmdCaps {
			payload[9] = byte(tfw.CryptoTrustZone)
		}
		return st, payload
	})
	return ethPeer{serialPeer: serialPeer{serial: dev, board: true}, eth: dev}
}

// The certificate row and the request row each want one key of a two-key
// device, and refuse the other in its place.
func TestE2EEthernetRowsTellTheDeviceIDKeyFromTheAliasKey(t *testing.T) {
	deviceID, alias := newP256Key(), newP256Key()

	t.Run("each key in its place", func(t *testing.T) {
		p := twoKeyPeer(t, deviceID, alias, deviceID, alias)
		assert.NoError(t, ethernetAliasCert(t, p, aliasNonce(0x40)))
		assert.True(t, ethernetCSRVerifies(t, p), "the alias key's request is refused")
	})
	t.Run("the alias key issues its own certificate", func(t *testing.T) {
		p := twoKeyPeer(t, deviceID, alias, alias, alias)
		assert.ErrorContains(t, ethernetAliasCert(t, p, aliasNonce(0x40)), "does not verify")
	})
	t.Run("the DeviceID key signs the request", func(t *testing.T) {
		p := twoKeyPeer(t, deviceID, alias, deviceID, deviceID)
		assert.False(t, ethernetCSRVerifies(t, p), "the DeviceID key's request is accepted")
	})
}

// Off the allow-list, a command is answered UNKNOWN_CMD over TCP and does
// nothing; the same command over serial, on the same device, still works.
func TestEthernetDeviceRefusesWhatIsNotOnTheAllowList(t *testing.T) {
	p := startEthernet(t)

	assert.Equal(t, tfw.StatusErrUnknownCmd, cliStatus(t, p.eth, "ping", "hello"), "ping over TCP")
	assert.Equal(t, tfw.StatusErrUnknownCmd, cliStatus(t, p.eth, "eeprom-write", "0x180", "01020304"), "eeprom-write over TCP")

	var got struct {
		Hex string `json:"hex"`
	}
	cliJSON(t, p.serial, &got, "eeprom-read", "0x180", "4")
	assert.NotEqual(t, "01020304", got.Hex, "a write refused over TCP reached the EEPROM")

	var echo struct {
		Echo string `json:"echo"`
	}
	cliJSON(t, p.serial, &echo, "ping", "hello")
	assert.Equal(t, "hello", echo.Echo, "ping over serial")
}

// The OTA staging ids are on the Ethernet allow-list (src/proto/link_eth.c,
// tfw_link_admits). The link refuses anything else with StatusErrUnknownCmd, so
// each one here is driven to an answer that is not that: tfwsim links the
// stager, and every answer below is the stager's.
func TestEthernetDeviceAdmitsTheOTAIdsOverTCP(t *testing.T) {
	p := startEthernet(t)

	assert.Equal(t, otaStatus{tfw.OTAIdle.String(), 0}, cliOTAStatus(t, p.eth), "ota-status over TCP")

	assert.Equal(t, tfw.StatusErrRange, cliStatus(t, p.eth, "ota-stage",
		writeFile(t, "odd.bin", make([]byte, 1000))), "OTA_BEGIN 1000 over TCP")

	var s otaStatus
	cliJSON(t, p.eth, &s, "ota-stage", writeFile(t, "img.bin", stageImage(512, 200)))
	assert.Equal(t, otaStatus{tfw.OTAComplete.String(), 512}, s, "BEGIN, DATA and END over TCP")
}

// The OTA ADR (docs/ota/adr-ota-image-format-and-trust.md, decision 8) and
// owner ruling 1881 TF-1: over TCP, OTA_AUTH, OTA_ACTIVATE and OTA_CONFIRM
// are admitted, and an activate or a confirm with no operator session is
// AUTH_REQUIRED; AUTH_CHALLENGE and OTA_INFO stay off the allow-list.
func TestEthernetDeviceAdmitsOTAControlButNotAuthOverTCP(t *testing.T) {
	p := startEthernet(t)
	_, keyPath := writeOperatorKey(t)

	for _, tc := range []struct {
		verb string
		args []string
		want tfw.Status
	}{
		{"auth", []string{hex.EncodeToString(p.serialNumber(t)), keyPath}, tfw.StatusErrUnknownCmd}, // AUTH_CHALLENGE
		{"ota-info", []string{"0"}, tfw.StatusErrUnknownCmd},
		{"ota-activate", []string{heldSig}, tfw.StatusErrAuthRequired},
		{"ota-confirm", []string{heldSig}, tfw.StatusErrAuthRequired},
	} {
		t.Run(tc.verb, func(t *testing.T) {
			assert.Equal(t, tc.want, cliStatus(t, p.eth, tc.verb, tc.args...))
		})
	}
}

// Both links at once: a host on serial is not shut out while the Ethernet
// link is up, and the two answers do not cross.
func TestEthernetAndSerialAreAnsweredSideBySide(t *testing.T) {
	p := startEthernet(t)
	a := cliAttest(t, p.serial, attestNonce(0x01))
	b := cliAttest(t, p.eth, attestNonce(0x02))
	assert.Equal(t, attestNonce(0x01), a[offNonce:offNonce+tfw.AttestNonceLen], "serial answer")
	assert.Equal(t, attestNonce(0x02), b[offNonce:offNonce+tfw.AttestNonceLen], "TCP answer")
}

// The network block the simulator booted with is the one the SDK encodes,
// read back through the device over serial.
func TestEthernetNetworkBlockReadsBackOverSerial(t *testing.T) {
	p := startEthernet(t)

	var got []byte
	for off := 0; off < tfw.NetConfigLen; off += tfw.EEPROMChunk {
		var r struct {
			Hex string `json:"hex"`
		}
		cliJSON(t, p.serial, &r, "eeprom-read", fmt.Sprint(tfw.NetConfigAddr+off), fmt.Sprint(tfw.EEPROMChunk))
		h, err := hex.DecodeString(r.Hex)
		require.NoError(t, err)
		got = append(got, h...)
	}
	require.Len(t, got, tfw.NetConfigLen)
	assert.Equal(t, []byte("TFNC"), got[:4], "block magic")
	assert.NotZero(t, int(got[28])<<8|int(got[29]), "block carries no endpoint port")
	assert.Equal(t, tfw.CRC16(got[:30]), uint16(got[30])|uint16(got[31])<<8, "block CRC")

	// The block decoded by the SDK from what the device read; on the simulator
	// it is simEthernetArgs's configuration. On either, it dials the endpoint
	// the row names, not the address the suite listens on.
	var cfg tfw.NetConfig
	require.NoError(t, cfg.UnmarshalBinary(got), "the SDK refuses the block the device read back")
	assert.Equal(t, p.endpoint, cfg.Endpoint, "the block dials somewhere other than the endpoint the row names")
	if !p.board {
		assert.Equal(t, net.HardwareAddr{0x02, 0x00, 0x00, 0x00, 0x00, 0x01}, cfg.MAC, "MAC")
		assert.Equal(t, netip.MustParseAddr("192.0.2.10"), cfg.IP, "IP")
		assert.Equal(t, netip.MustParseAddr("255.255.255.0"), cfg.Mask, "mask")
		assert.Equal(t, netip.MustParseAddr("192.0.2.1"), cfg.Gateway, "gateway")
		assert.Equal(t, netip.MustParseAddr("127.0.0.1"), cfg.Endpoint.Addr(), "endpoint address")
	}
	cliCaps(t, p.eth)
}
