// Command tfw-dice-check checks the DICE report our non-secure application on
// TF-M writes to its UART (src/tz/tfm/ns/dice_report.h, #608 slice 3) against
// go-xkms device-attest-01's "dice" evidence verifier: the alias certificate
// the TF-M DICE partition minted for the report's nonce, signed by the
// DeviceID key it reported. make tfm-qemu-test runs it on the QEMU mps2-an521
// log, make tfm-dice-host-check on the host build of the same partition.
//
//	tfw-dice-check [-tier software|hardware] <uart-log>
//
// Exit 0 when the report checks, 1 when it does not, 2 on a usage error.
package main

import (
	"flag"
	"fmt"
	"io"
	"os"
)

func main() {
	os.Exit(run(os.Args[1:], os.Stdout, os.Stderr))
}

func run(args []string, stdout, stderr io.Writer) int {
	fs := flag.NewFlagSet("tfw-dice-check", flag.ContinueOnError)
	fs.SetOutput(stderr)
	tier := fs.String("tier", string(TierSoftware),
		"the tier the partition was started at: software (notSecure set) or hardware (no flag)")
	if err := fs.Parse(args); err != nil {
		return 2
	}
	if fs.NArg() != 1 {
		fmt.Fprintln(stderr, "usage: tfw-dice-check [-tier software|hardware] <uart-log>")
		return 2
	}
	if t := Tier(*tier); t != TierSoftware && t != TierHardware {
		fmt.Fprintf(stderr, "tfw-dice-check: -tier %q is not software or hardware\n", *tier)
		return 2
	}
	log, err := os.ReadFile(fs.Arg(0))
	if err != nil {
		fmt.Fprintln(stderr, "tfw-dice-check:", err)
		return 1
	}
	r, err := Parse(log)
	if err != nil {
		fmt.Fprintln(stderr, err)
		return 1
	}
	ev, err := Check(r, Tier(*tier))
	if err != nil {
		fmt.Fprintln(stderr, err)
		return 1
	}
	fmt.Fprintf(stdout, "tfw-dice-check: green: alias certificate (%d bytes) signed by the reported DeviceID key, nonce bound, UEID %x, flags %s\n",
		len(r.Cert), ev.Ueid, ev.Flags)
	return 0
}
