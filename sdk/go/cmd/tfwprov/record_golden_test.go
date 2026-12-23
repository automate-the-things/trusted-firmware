// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"flag"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

// The provisioning record is a public surface (docs/public-surface-stability/): the
// device registry ingests it and a later tfwprov resumes it (--commit and
// --verify after --bake-eeprom). testdata/records/ keeps the records tfwprov
// wrote, named with the release that wrote them; the current tfwprov must
// read each one and rewrite it byte for byte. Re-record with
//
//	go test ./cmd/tfwprov -run TestRecordGoldens -update-records
//
// which adds this release's records beside the earlier ones and never
// replaces those.
var updateRecords = flag.Bool("update-records", false, "write this release's provisioning record goldens to testdata/records")

const recordGoldenDir = "testdata/records"

// releaseVersion is the repository's VERSION, the name a golden is recorded
// under.
func releaseVersion(t *testing.T) string {
	t.Helper()
	raw, err := os.ReadFile("../../../../VERSION")
	if err != nil {
		t.Fatal(err)
	}
	return "v" + strings.TrimSpace(string(raw))
}

// recordGoldens writes the two records tfwprov writes: after --bake-eeprom
// (the UEID alone), and after --commit (the UEID and the DeviceID point).
func recordGoldens(t *testing.T) {
	t.Helper()
	rel := releaseVersion(t)
	if err := os.MkdirAll(recordGoldenDir, 0o750); err != nil {
		t.Fatal(err)
	}
	baked := filepath.Join(recordGoldenDir, rel+"-baked.json")
	committed := filepath.Join(recordGoldenDir, rel+"-committed.json")
	for _, p := range []string{baked, committed} {
		_ = os.Remove(p)
	}
	if err := recordSerial(baked, testSerial(t, testSerialHex)); err != nil {
		t.Fatal(err)
	}
	if err := recordSerial(committed, testSerial(t, testSerialHex)); err != nil {
		t.Fatal(err)
	}
	if err := recordPoint(committed, mustHex(t, p256GeneratorHex)); err != nil {
		t.Fatal(err)
	}
}

func TestRecordGoldens(t *testing.T) {
	if *updateRecords {
		recordGoldens(t)
	}
	paths, err := filepath.Glob(filepath.Join(recordGoldenDir, "*.json"))
	if err != nil {
		t.Fatal(err)
	}
	if len(paths) == 0 {
		t.Fatalf("no provisioning record goldens in %s", recordGoldenDir)
	}
	for _, golden := range paths {
		t.Run(filepath.Base(golden), func(t *testing.T) {
			want := readFile(t, golden)
			path := recordPath(t)
			writeFile(t, path, want)
			r, err := readRecord(path)
			if err != nil {
				t.Fatalf("the current tfwprov does not read %s: %v", golden, err)
			}
			if r.layout() != recordVersion {
				t.Fatalf("%s is layout %d, want %d", golden, r.layout(), recordVersion)
			}
			if r.UEID != ueidOf(testSerial(t, testSerialHex)) {
				t.Fatalf("%s ueid = %s", golden, r.UEID)
			}
			// The rewrite --commit and --verify make must keep every byte.
			if err := writeRecord(path, r); err != nil {
				t.Fatal(err)
			}
			if got := readFile(t, path); got != want {
				t.Fatalf("rewrite of %s =\n%s\nwant\n%s", golden, got, want)
			}
		})
	}
}

func TestRecordVersionAbsentIsOneAndOthersAreRefused(t *testing.T) {
	const ueid = `"ueid":"AQABAgMEBQYHCAkKCwwNDg8"`
	for body, want := range map[string]int{
		`{` + ueid + `}`:             1,
		`{"version":1,` + ueid + `}`: 1,
	} {
		path := recordPath(t)
		writeFile(t, path, body)
		r, err := readRecord(path)
		if err != nil {
			t.Fatalf("%s: %v", body, err)
		}
		if r.layout() != want {
			t.Fatalf("%s: layout %d, want %d", body, r.layout(), want)
		}
	}
	for _, body := range []string{
		`{"version":0,` + ueid + `}`,
		`{"version":2,` + ueid + `}`,
		`{"version":"1",` + ueid + `}`,
	} {
		path := recordPath(t)
		writeFile(t, path, body)
		_, err := readRecord(path)
		wantRecordError(t, err, body)
	}
}

func TestNewRecordCarriesNoVersionMember(t *testing.T) {
	path := recordPath(t)
	if err := recordSerial(path, testSerial(t, testSerialHex)); err != nil {
		t.Fatal(err)
	}
	if strings.Contains(readFile(t, path), "version") {
		t.Fatalf("a version-1 record is written without its version member:\n%s", readFile(t, path))
	}
}
