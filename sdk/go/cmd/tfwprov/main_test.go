// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"errors"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

// An empty value is most often a shell variable nobody set. Taken for a flag
// not given, it lets a commit go on with no template or no record, so main
// refuses it before it opens the port or writes a file.
func TestMainRefusesAFlagGivenEmpty(t *testing.T) {
	dir := t.TempDir()
	port := filepath.Join(dir, "no-such-port")
	out := filepath.Join(dir, "out.eep")
	serial := strings.Repeat("01", 16)
	for _, tc := range []struct {
		name, flag string
		args       []string
	}{
		{"commit, --config", "config", []string{"--commit", "--yes-i-mean-it", "--config", "", port}},
		{"commit, --config=", "config", []string{"--commit", "--yes-i-mean-it", "--config=", port}},
		{"dry-run, --config", "config", []string{"--dry-run", "--config", "", port}},
		{"verify, --record", "record", []string{"--verify", "--record", "", port}},
		{"dry-run, --write-pubkey", "write-pubkey", []string{"--dry-run", "--write-pubkey", "", port}},
		{"bake, --operator-pubkey", "operator-pubkey", []string{"--bake-eeprom", "--serial", serial, "--out", out, "--operator-pubkey", ""}},
		{"bake, --out empty and then named", "out", []string{"--bake-eeprom", "--serial", serial, "--out", "", "--out", out}},
		{"bake, --mac= and then named", "mac", []string{"--bake-netblock", "--mac=", "--mac", "02:00:00:00:00:01", "--dhcp", "--endpoint", "192.0.2.1:7000", "--out", out}},
	} {
		t.Run(tc.name, func(t *testing.T) {
			code, first := runMain(t, tc.args...)
			if code != 1 {
				t.Errorf("exit code = %d, want 1", code)
			}
			if want := "tfwprov: --" + tc.flag + " was given an empty value: give it one, or leave the flag out"; first != want {
				t.Errorf("stderr first line = %q, want %q", first, want)
			}
		})
	}
	if _, err := os.Stat(out); !errors.Is(err, os.ErrNotExist) {
		t.Errorf("a refused bake left its output file: %v", err)
	}
}

// The usage text names a string flag's type, and prints no error for it.
func TestUsageDescribesAStringFlag(t *testing.T) {
	code, usage := runMainStderr(t, "-h")
	if code != 0 {
		t.Errorf("exit code = %d, want 0", code)
	}
	if want := "\n  -record string\n"; !strings.Contains(usage, want) {
		t.Errorf("usage has no %q:\n%s", want, usage)
	}
	if strings.Contains(usage, "panic") {
		t.Errorf("usage reports a panic:\n%s", usage)
	}
}

func TestRejectBakeFlagsAcceptsAWireModeWithNoBakeFlags(t *testing.T) {
	if err := rejectBakeFlags("", "", "", ""); err != nil {
		t.Fatalf("no bake flags set: got %v, want nil", err)
	}
}

func TestRejectBakeFlagsRefusesEachBakeFlag(t *testing.T) {
	cases := []struct {
		name                            string
		serial, hash, opKey, out, wants string
	}{
		{"serial", "a6e0000000000000000000000000c0de", "", "", "", "serial"},
		{"pubkey-hash", "", "00", "", "", "pubkey-hash"},
		{"operator-pubkey", "", "", "00", "", "operator-pubkey"},
		{"out", "", "", "", "platform.eep", "out"},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			err := rejectBakeFlags(c.serial, c.hash, c.opKey, c.out)
			var be *bakeFlagError
			if !errors.As(err, &be) {
				t.Fatalf("got %v, want *bakeFlagError", err)
			}
			if be.flag != c.wants {
				t.Fatalf("flag = %q, want %q", be.flag, c.wants)
			}
		})
	}
}

func TestLockWord(t *testing.T) {
	for _, tc := range []struct {
		locked bool
		want   string
	}{
		{true, "LOCKED"},
		{false, "open"},
	} {
		if got := lockWord(tc.locked); got != tc.want {
			t.Errorf("lockWord(%v) = %q, want %q", tc.locked, got, tc.want)
		}
	}
}
