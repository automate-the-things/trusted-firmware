// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package tfw

import (
	"crypto/ecdh"
	"crypto/ed25519"
	"crypto/sha256"
	"errors"
	"flag"
	"io/fs"
	"net"
	"net/netip"
	"os"
	"path/filepath"
	"testing"

	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"
)

// The EEPROM platform block (platform.go) and the network block (netcfg.go)
// are persistent layouts: a device keeps them across every update. The
// constant tests compare the Go copy with the C headers, which a change made
// in both languages passes. These recorded files do not move with the code:
// each is the bytes a release wrote, named with that release, and the
// current encoders must still write them from the same inputs.
// test/unit/boot/test_boot_platform.c and test/unit/test_netcfg_mutate.c
// read the same files with the firmware's parsers.
//
// A file is recorded once, by the encoders of the release it is named with:
//
//	cd sdk/go && go test . -run '^TestEEPROMGoldens$' -record-eeprom v0.5.2-alpha
//
// The recorder never rewrites a file. A new layout takes a new version and
// a new file; the old file then stays to show the new code refuses it.
var recordEEPROM = flag.String("record-eeprom", "", "write test/data/eeprom/<release>-*.bin for this release; never rewrites a file")

// eepromGoldenDir is test/data/eeprom from sdk/go, the module root.
const eepromGoldenDir = "../../test/data/eeprom"

// eepromGoldenRelease names the recordings this test reads.
const eepromGoldenRelease = "v0.5.2-alpha"

// eepromGoldenSerial counts up from 0x40: no byte equals another field's.
func eepromGoldenSerial() [SerialLen]byte {
	var s [SerialLen]byte
	for i := range s {
		s[i] = byte(0x40 + i)
	}
	return s
}

// eepromGoldenPubkeyHash is SHA-256 of an Ed25519 public key made for this
// test from a fixed seed.
func eepromGoldenPubkeyHash() [PubkeyHashLen]byte {
	seed := sha256.Sum256([]byte("tfw eeprom golden: boot signing key"))
	pub := ed25519.NewKeyFromSeed(seed[:]).Public().(ed25519.PublicKey)
	return sha256.Sum256(pub)
}

// eepromGoldenOperatorPubkey is the X||Y of a P-256 key made for this test
// from a fixed scalar.
func eepromGoldenOperatorPubkey(t *testing.T) [OperatorPubkeyLen]byte {
	scalar := sha256.Sum256([]byte("tfw eeprom golden: operator key"))
	priv, err := ecdh.P256().NewPrivateKey(scalar[:])
	require.NoError(t, err)
	var op [OperatorPubkeyLen]byte
	copy(op[:], priv.PublicKey().Bytes()[1:]) // drop the 0x04 point prefix
	return op
}

// eepromGoldenNetConfigs are the network blocks recorded: documentation
// addresses (RFC 5737) and locally administered MACs, a different value in
// every field.
var eepromGoldenNetConfigs = []struct {
	file string
	cfg  NetConfig
}{
	{"netcfg-static", NetConfig{
		MAC:      net.HardwareAddr{0x02, 0x5E, 0x10, 0x00, 0x00, 0x01},
		IP:       netip.MustParseAddr("192.0.2.10"),
		Mask:     netip.MustParseAddr("255.255.255.0"),
		Gateway:  netip.MustParseAddr("192.0.2.1"),
		Endpoint: netip.MustParseAddrPort("192.0.2.20:7020"),
	}},
	{"netcfg-dhcp", NetConfig{
		DHCP:     true,
		MAC:      net.HardwareAddr{0x06, 0x5E, 0x10, 0x00, 0x00, 0x02},
		IP:       netip.AddrFrom4([4]byte{}),
		Mask:     netip.AddrFrom4([4]byte{}),
		Gateway:  netip.AddrFrom4([4]byte{}),
		Endpoint: netip.MustParseAddrPort("192.0.2.30:7021"),
	}},
}

// eepromGoldenPath is the file of one recording.
func eepromGoldenPath(release, name string) string {
	return filepath.Join(eepromGoldenDir, release+"-"+name+".bin")
}

// eepromRecord writes one recording and refuses to replace a file that is
// there: a recorded release is never rewritten.
func eepromRecord(t *testing.T, name string, b []byte) {
	path := eepromGoldenPath(*recordEEPROM, name)
	require.NoError(t, os.MkdirAll(eepromGoldenDir, 0o755))
	f, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o644)
	if errors.Is(err, fs.ErrExist) {
		t.Fatalf("%s is recorded already: a new layout takes a new version and a new file", path)
	}
	require.NoError(t, err)
	_, err = f.Write(b)
	require.NoError(t, err)
	require.NoError(t, f.Close())
}

// eepromGolden reads one recording of eepromGoldenRelease. A missing file
// fails: the tree moved or the recording was lost, never a skip.
func eepromGolden(t *testing.T, name string, n int) []byte {
	path := eepromGoldenPath(eepromGoldenRelease, name)
	b, err := os.ReadFile(path)
	require.NoError(t, err, "the recorded %s block", name)
	require.Len(t, b, n, "%s", path)
	return b
}

func TestEEPROMGoldens(t *testing.T) {
	block := BuildPlatformBlock(eepromGoldenSerial(), eepromGoldenPubkeyHash(), eepromGoldenOperatorPubkey(t))
	if *recordEEPROM != "" {
		eepromRecord(t, "platform-block", block[:])
		for _, g := range eepromGoldenNetConfigs {
			b, err := g.cfg.MarshalBinary()
			require.NoError(t, err, g.file)
			eepromRecord(t, g.file, b)
		}
	}

	t.Run("platform-block", func(t *testing.T) {
		want := eepromGolden(t, "platform-block", PlatformBlockLen)
		require.Equal(t, want, block[:],
			"BuildPlatformBlock no longer writes %s: a layout change takes a new TFW_BOOT_EE_VERSION and a new file",
			eepromGoldenPath(eepromGoldenRelease, "platform-block"))
		assert.Equal(t, platformVersion, want[platformOffLayout], "the recorded layout version")
	})
	for _, g := range eepromGoldenNetConfigs {
		t.Run(g.file, func(t *testing.T) {
			path := eepromGoldenPath(eepromGoldenRelease, g.file)
			want := eepromGolden(t, g.file, NetConfigLen)
			got, err := g.cfg.MarshalBinary()
			require.NoError(t, err)
			require.Equal(t, want, got,
				"MarshalBinary no longer writes %s: a layout change takes a new TFW_NETCFG_VERSION and a new file", path)

			var back NetConfig
			require.NoError(t, back.UnmarshalBinary(want), "%s", path)
			assert.Equal(t, g.cfg, back, "UnmarshalBinary of %s", path)
		})
	}
}
