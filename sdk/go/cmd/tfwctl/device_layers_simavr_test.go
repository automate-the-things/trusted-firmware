//go:build simavr

package main

import (
	"bytes"
	"context"
	"errors"
	"fmt"
	"net"
	"os"
	"os/exec"
	"strings"
	"sync"
	"testing"
	"time"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
)

// A real version-3 image's round (#1555): the ATmega2560 image, built with
// ALIAS_UCCS_V3=1 and an application, boots through tfw-boot under simavr on
// the soft row, dials this test over the harness's TCP bridge and answers
// ATTEST_CERT; the SDK reads the layers from the certificate it minted.
// `make integration-test-boot-4` builds the images and runs these tests.

const (
	// From the harness's start to the image's dial: a soft-root boot in emulated time.
	layersDialWait = 10 * time.Minute
	// One reply of the soft mint, which is minutes of wall time under simavr.
	layersReplyWait = 10 * time.Minute
	// From the closed connection to the harness's own exit.
	layersExitWait = time.Minute
)

// layersRound is one image's answer and the reference CoSWID its build wrote.
type layersRound struct {
	set tfw.DeviceLayerSet
	ref []byte
}

// The two tests of the example application read one round: a mint is slow.
var exampleRound = sync.OnceValues(func() (layersRound, error) {
	return runLayersRound("TFW_APP_ELF")
})

func TestSimavrVersion3NamesFirmwareAndApplication(t *testing.T) {
	t.Parallel()
	r, err := exampleRound()
	if err != nil {
		t.Fatal(err)
	}
	// test/app/example/example.c's tfw_app_evidence: E0 E1 .. FF.
	var want [tfw.ApplicationEvidenceLen]byte
	for i := range want {
		want[i] = 0xE0 + byte(i)
	}
	if got := layerNamed(t, r.set, 1, "app"); got != want {
		t.Errorf("app = %x, want the evidence the application reports, %x", got, want)
	}
}

func TestSimavrVersion3FirmwareLayerIsTheReferenceTags(t *testing.T) {
	t.Parallel()
	r, err := exampleRound()
	if err != nil {
		t.Fatal(err)
	}
	expectReferenceFirmware(t, r)
}

func TestSimavrVersion3ApplicationWithoutEvidenceIsAZeroLayer(t *testing.T) {
	t.Parallel()
	r, err := runLayersRound("TFW_APP_NO_EVIDENCE_ELF")
	if err != nil {
		t.Fatal(err)
	}
	if got := layerNamed(t, r.set, 1, "app"); got != [tfw.ApplicationEvidenceLen]byte{} {
		t.Errorf("app = %x, want 32 zero bytes: the application reports no evidence", got)
	}
	expectReferenceFirmware(t, r)
}

// layerNamed is layer i of a set that must be exactly "fw" then "app".
func layerNamed(t *testing.T, set tfw.DeviceLayerSet, i int, name string) [tfw.ApplicationEvidenceLen]byte {
	t.Helper()
	if len(set.Layers) != 2 || set.Layers[0].Name != "fw" || set.Layers[1].Name != "app" {
		t.Fatalf("layers = %+v, want exactly fw then app", set.Layers)
	}
	if set.Layers[i].Name != name {
		t.Fatalf("layer %d is %q, want %q", i, set.Layers[i].Name, name)
	}
	return set.Layers[i].Measurement
}

// expectReferenceFirmware holds the "fw" layer to the build's reference CoSWID.
func expectReferenceFirmware(t *testing.T, r layersRound) {
	t.Helper()
	got := layerNamed(t, r.set, 0, "fw")
	want, err := referenceFirmware(r.ref)
	if err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(got[:], want) {
		t.Errorf("fw = %x, want the reference CoSWID's digest %x", got, want)
	}
}

// referenceFirmware is the "fw" file-entry's digest in the reference CoSWID,
// found by the entry's bytes as scripts/ref_coswid.py writes them:
// {7: [1, h'<32 bytes>'], 24: "fw"}.
func referenceFirmware(ref []byte) ([]byte, error) {
	head := []byte{0xA2, 0x07, 0x82, 0x01, 0x58, 0x20}
	tail := []byte{0x18, 0x18, 0x62, 'f', 'w'}
	var found []byte
	for i := 0; i+len(head)+tfw.ApplicationEvidenceLen+len(tail) <= len(ref); i++ {
		digest := i + len(head)
		end := digest + tfw.ApplicationEvidenceLen
		if !bytes.HasPrefix(ref[i:], head) || !bytes.HasPrefix(ref[end:], tail) {
			continue
		}
		if found != nil {
			return nil, errors.New("the reference CoSWID holds two fw file-entries")
		}
		found = ref[digest:end]
	}
	if found == nil {
		return nil, fmt.Errorf("the reference CoSWID holds no fw file-entry: %x", ref)
	}
	return found, nil
}

// runLayersRound boots the image named by appVar under the boot harness and
// reads its layers from one ATTEST_CERT over TCP. It takes no testing.T, as
// two tests share a round; an error carries the harness's report.
func runLayersRound(appVar string) (r layersRound, err error) {
	paths := map[string]string{}
	for _, name := range []string{"TFW_BOOT_HARNESS", "TFW_BOOT_ELF", appVar} {
		p := os.Getenv(name)
		if p == "" {
			return r, fmt.Errorf("%s is not set -- run `make integration-test-boot-4`, which builds the harness and the images", name)
		}
		paths[name] = p
	}
	// make firmware writes the reference beside the image.
	if r.ref, err = os.ReadFile(strings.TrimSuffix(paths[appVar], ".elf") + ".coswid"); err != nil {
		return r, fmt.Errorf("the image's reference CoSWID: %w", err)
	}

	raw, err := net.ListenTCP("tcp", &net.TCPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		return r, err
	}
	l := tfw.NewListener(raw, tfw.WithTimeout(layersReplyWait))
	defer func() { _ = l.Close() }()
	if err = raw.SetDeadline(time.Now().Add(layersDialWait)); err != nil {
		return r, err
	}

	// #nosec G204 -- the paths are the make target's own builds.
	cmd := exec.Command(paths["TFW_BOOT_HARNESS"], paths["TFW_BOOT_ELF"], paths[appVar], "net-bridge", "w5100")
	cmd.Env = append(os.Environ(), fmt.Sprintf("TFW_SIMAVR_NET_PEER=%d", raw.Addr().(*net.TCPAddr).Port))
	var report bytes.Buffer
	cmd.Stdout, cmd.Stderr = &report, &report
	if err = cmd.Start(); err != nil {
		return r, err
	}
	exited := make(chan struct{})
	var exit error
	go func() {
		exit = cmd.Wait()
		// A harness that ends before it dials must not leave Accept waiting.
		_ = l.Close()
		close(exited)
	}()
	defer func() {
		_ = cmd.Process.Kill() // no effect on a harness that has exited
		<-exited
		if err != nil {
			err = fmt.Errorf("%w\nboot harness:\n%s", err, report.String())
		}
	}()

	dev, err := l.Accept()
	if err != nil {
		return r, fmt.Errorf("the image did not dial: %w", err)
	}
	defer func() {
		// The harness prints its checks as it exits, so a failed round gives it
		// the closed connection to exit on before it is killed.
		_ = dev.Close()
		select {
		case <-exited:
		case <-time.After(layersExitWait):
		}
	}()
	nonce := bytes.Repeat([]byte{0x5A}, tfw.AliasNonceLen)
	der, err := dev.AttestCert(context.Background(), nonce)
	if err != nil {
		return r, fmt.Errorf("ATTEST_CERT: %w", err)
	}
	uccs, err := tfw.AliasUCCS(der)
	if err != nil {
		return r, err
	}
	if !bytes.Contains(uccs, nonce) {
		return r, errors.New("the claims set does not carry this round's nonce")
	}
	if r.set, err = tfw.DeviceLayers(uccs); err != nil {
		return r, err
	}

	// The harness's own checks (the boot, the dial, the bridge) must pass too.
	if err = dev.Close(); err != nil {
		return r, err
	}
	select {
	case <-exited:
	case <-time.After(layersExitWait):
		return r, errors.New("the harness did not exit when the connection closed")
	}
	if exit != nil {
		return r, fmt.Errorf("the harness's own checks: %w", exit)
	}
	return r, nil
}
