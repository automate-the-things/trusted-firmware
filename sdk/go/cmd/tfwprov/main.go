// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

// Command tfwprov provisions a trusted-firmware device's identity: its secure
// element or, on a part with none, the UDS it burns into its own eFuse.
//
// THE GUARD IS THE REASON THIS TOOL EXISTS. It is not a convenience wrapper
// around a handful of writes; it is three modes around a procedure whose middle
// step cannot be undone. An ATECC608A's config and data zones, once locked,
// stay locked -- no erase, no reset, no factory command -- so a wrong template
// is a part that goes in the bin and, if it is soldered down, a board that goes
// with it.
//
//	--dry-run   prints the plan and touches nothing
//	--verify    reads the part back and compares it against the template
//	--commit    writes, and demands --yes-i-mean-it before it will
//
// Run --commit on a spare part first. That is the procedure, not a precaution.
//
// The part says which tier it is. One whose UDS is an eFuse key (the ESP32's
// hmac-p256 tier) has no config zone, so it takes no template: --commit burns
// the UDS once, and --verify reads the DeviceID point back (uds.go).
//
// The device must be running a PROVISIONING image. A production firmware is
// built with TFW_FEATURE_PROVISION 0 and has no handler for any of these
// commands -- it answers "unknown command" -- because a device that can be
// re-provisioned over its own command channel has no identity worth attesting
// to.
//
// A fourth, unrelated mode, --bake-eeprom, writes the platform-reserved
// EEPROM block -- the device serial, among other fields -- as a .eep image
// flashed BEFORE any of the above. It opens no port and touches no element:
// see include/tfw/boot.h and docs/device-provisioning/ for why that field
// cannot be written any other way. --bake-netblock writes the Ethernet
// network block after it (sdk/go/netcfg.go) the same way, and the two
// together write one image of both.
package main

import (
	"context"
	"encoding/hex"
	"errors"
	"flag"
	"fmt"
	"os"
	"time"

	"github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/jeremyhahn/trusted-firmware/sdk/go/serialport"
)

func usage() {
	fmt.Fprint(os.Stderr, `tfwprov -- provision a trusted-firmware device's identity

  tfwprov [flags] <port>

exactly one mode is required

  --dry-run    print the plan; write nothing
  --verify     read the part back and check it
  --commit     write. IRREVERSIBLE. requires --yes-i-mean-it

the part says which tier it is: a secure-element part requires --config, the
template it is checked against; an eFuse-UDS part (ESP32 hmac-p256) refuses
--config, and --commit burns its UDS once

a separate mode, taking no port and no --config:

  --bake-eeprom --serial <hex16> --out <file.eep>   write a platform-block .eep image
                [--pubkey-hash <hex32>] [--operator-pubkey <hex64>]
  --bake-netblock --mac <aa:bb:..> --ip <a.b.c.d/prefix> --gateway <a.b.c.d>
                --endpoint <a.b.c.d:port> --out <file.eep>   write a network-block .eep image
                [--mask <a.b.c.d> in place of the /prefix]
                [--dhcp in place of --ip/--mask/--gateway: leased by a DHCP=1 build]
  both together write one image of both blocks, EEPROM [0x000, 0x0C0) and [0x140, 0x160)

a separate mode, taking a port and no --config:

  --write-pubkey <file> --slot <n> <port>   write a P-256 public key into slot n
                (2: image signing, 15: secure boot) and check its read-back;
                the file is the raw 64-byte X||Y or a PEM PUBLIC KEY

the provisioning record, a JSON claims set (RFC 9711 ueid, RFC 7800 cnf.jwk):

  --bake-eeprom ... --record <file.json>   start it with the device's UEID
  --commit/--verify ... --record <file.json>   join the DeviceID point to it

flags
`)
	unwatchFlags(flag.CommandLine)
	flag.PrintDefaults()
	fmt.Fprint(os.Stderr, `
Neither a locked element nor a burned UDS can be undone. Run --commit on a spare part first.
See docs/device-provisioning/user.md.
`)
}

// bakeWireFlags are the wire-mode flags the bake modes refuse: a bake opens
// no port and reads no template, so taking one silently would let a record
// look template-checked when no template was read.
var bakeWireFlags = map[string]bool{"config": true, "yes-i-mean-it": true, "baud": true, "timeout": true}

func main() {
	var (
		dryRun     = flag.Bool("dry-run", false, "print the plan and change nothing")
		verify     = flag.Bool("verify", false, "read the part back and check it")
		commit     = flag.Bool("commit", false, "write; irreversible")
		bakeEEPROM = flag.Bool("bake-eeprom", false, "write a platform-block .eep image; touches no device (see --serial, --out)")
		confirm    = flag.Bool("yes-i-mean-it", false, "required by --commit")
		cfgPath    = flag.String("config", "", "provisioning template (key = value; see sdk/go/templates); required on a secure-element part, refused on an eFuse-UDS part")
		baud       = flag.Int("baud", serialport.DefaultBaud, "serial baud rate")
		timeout    = flag.Duration("timeout", 30*time.Second, "how long to wait for a reply")
		confirm2   = flag.Bool("force", false, "deprecated alias; refused, use --yes-i-mean-it")
		serialHex  = flag.String("serial", "", "--bake-eeprom: 16-byte device serial, hex")
		hashHex    = flag.String("pubkey-hash", "", "--bake-eeprom: 32-byte SHA-256 of the bootloader's Ed25519 pubkey, hex (element tier: omit)")
		opKeyHex   = flag.String("operator-pubkey", "", "--bake-eeprom: 64-byte P-256 operator public key (X||Y), hex -- the AUTH_CHALLENGE/AUTH_RESPONSE trust anchor, element tier only")
		outPath    = flag.String("out", "", "--bake-eeprom/--bake-netblock: the .eep file to write")
		bakeNet    = flag.Bool("bake-netblock", false, "write a network-block .eep image at 0x140; touches no device (with --bake-eeprom: one image of both)")
		recordPath = flag.String("record", "", "--bake-eeprom: start a provisioning record (JSON: EAT ueid); --commit/--verify: join the DeviceID point to it (cnf.jwk)")
		writeKey   = flag.String("write-pubkey", "", "write a P-256 public key into an element slot: a file of the raw 64-byte X||Y or a PEM PUBLIC KEY; with --slot")
		slot       = flag.Int("slot", -1, "--write-pubkey: the slot to write (2: image signing, 15: secure boot)")
		nf         netblockFlags
	)
	flag.StringVar(&nf.mac, "mac", "", "--bake-netblock: the device's MAC, aa:bb:cc:dd:ee:ff (unicast)")
	flag.StringVar(&nf.ip, "ip", "", "--bake-netblock: the device's IPv4 address, a.b.c.d or a.b.c.d/prefix")
	flag.StringVar(&nf.mask, "mask", "", "--bake-netblock: the netmask, a.b.c.d (or give a prefix on --ip)")
	flag.StringVar(&nf.gateway, "gateway", "", "--bake-netblock: the gateway, a.b.c.d; 0.0.0.0 for none")
	flag.StringVar(&nf.endpoint, "endpoint", "", "--bake-netblock: the host the device connects to, a.b.c.d:port")
	flag.BoolVar(&nf.dhcp, "dhcp", false, "--bake-netblock: lease the address, mask and gateway by DHCP, in place of --ip/--mask/--gateway")
	flag.Usage = usage
	emptyFlag := watchEmptyFlags(flag.CommandLine)
	flag.Parse()

	if err := emptyFlag(); err != nil {
		fail(err)
	}
	if *confirm2 {
		// Refused rather than accepted as a synonym. --force is the flag
		// someone types from muscle memory, which is exactly the reflex this
		// tool exists to interrupt.
		fail(errors.New("--force is not accepted; --commit requires --yes-i-mean-it"))
	}

	// --write-pubkey is its own mode: a key file, a slot and a port, and no
	// element template, since it writes one slot and checks only that slot.
	if *writeKey != "" || *slot != -1 {
		var set []string
		flag.Visit(func(f *flag.Flag) { set = append(set, f.Name) })
		if err := runWritePubKey(set, flag.Args(), *writeKey, *slot, *baud, *timeout); err != nil {
			fail(err)
		}
		return
	}

	// --bake-eeprom is its own mode: it opens no serial port and needs no
	// element template, because it writes a FILE the device has not been
	// flashed with yet. Kept out of the modes/NArg check below, which is
	// entirely about the wire-provisioning modes.
	//
	// --bake-netblock is the same kind of mode for the network block, and the
	// two together write one image of both.
	if *bakeEEPROM || *bakeNet {
		mode := "--bake-eeprom"
		if !*bakeEEPROM {
			mode = "--bake-netblock"
		}
		if *dryRun || *verify || *commit {
			fail(fmt.Errorf("%s is its own mode; it does not combine with --dry-run/--verify/--commit", mode))
		}
		var set []string
		flag.Visit(func(f *flag.Flag) { set = append(set, f.Name) })
		for _, name := range set {
			if bakeWireFlags[name] {
				fail(fmt.Errorf("--%s does not combine with %s, which opens no port and reads no template", name, mode))
			}
		}
		if flag.NArg() != 0 {
			fail(fmt.Errorf("%s takes no positional argument (it opens no port); did you mean to drop the port, or to run one of --dry-run/--verify/--commit instead?", mode))
		}
		if *outPath == "" {
			fail(fmt.Errorf("%s requires --out", mode))
		}
		if *bakeEEPROM && *serialHex == "" {
			fail(errors.New("--bake-eeprom requires --serial (16 bytes, hex)"))
		}
		if !*bakeEEPROM && (*serialHex != "" || *hashHex != "" || *opKeyHex != "") {
			fail(errors.New("--serial/--pubkey-hash/--operator-pubkey belong to --bake-eeprom; pass it too for one image of both blocks"))
		}
		if !*bakeNet && nf.any() {
			fail(errors.New("--mac/--ip/--mask/--gateway/--endpoint/--dhcp belong to --bake-netblock; pass it too for one image of both blocks"))
		}
		if !*bakeEEPROM && *recordPath != "" {
			fail(errors.New("--record needs the serial: pass --bake-eeprom --serial; the network block is not part of the record"))
		}
		if err := runBake(*outPath, *bakeEEPROM, *serialHex, *hashHex, *opKeyHex, *bakeNet, nf, *recordPath); err != nil {
			fail(err)
		}
		return
	}

	modes := 0
	for _, m := range []bool{*dryRun, *verify, *commit} {
		if m {
			modes++
		}
	}
	if modes != 1 || flag.NArg() != 1 {
		usage()
		os.Exit(2)
	}
	if err := rejectBakeFlags(*serialHex, *hashHex, *opKeyHex, *outPath); err != nil {
		fail(err)
	}
	if nf.any() {
		fail(errors.New("--mac/--ip/--mask/--gateway/--endpoint/--dhcp belong to --bake-netblock; --dry-run/--verify/--commit do not use them"))
	}
	if *dryRun && *recordPath != "" {
		fail(errors.New("--record is written by --bake-eeprom, --commit and --verify; --dry-run changes nothing"))
	}
	if *commit && !*confirm {
		fail(errors.New("--commit is irreversible on this part: pass --yes-i-mean-it"))
	}

	// Whether the part takes a template is the part's answer: provision asks.
	var tmpl *template
	if *cfgPath != "" {
		var err error
		if tmpl, err = loadTemplate(*cfgPath); err != nil {
			fail(err)
		}
	}

	link, err := serialport.Open(flag.Arg(0), *baud)
	if err != nil {
		fail(err)
	}
	// By here every step has reported its own result; a Close error on the
	// way out changes nothing written to the device.
	defer func() { _ = link.Close() }()

	mode := "--dry-run"
	switch {
	case *verify:
		mode = "--verify"
	case *commit:
		mode = "--commit"
	}
	if err := provision(context.Background(), tfw.New(link, tfw.WithTimeout(*timeout)), tmpl, mode, *recordPath); err != nil {
		fail(err)
	}
}

// provision is everything a wire mode sends: ProvInfo, then the mode's steps.
// It is the whole of tfwprov's traffic to a device, so a test that drives it
// sees every frame the tool can send.
//
// The part chooses the tier (readTier). tmpl is nil when no --config was given; a template that is
// missing on one tier, or given on the other, stops the run at that read.
func provision(ctx context.Context, dev *tfw.Device, tmpl *template, mode, recordPath string) error {
	info, efuse, err := readTier(ctx, dev)
	if efuse {
		fmt.Println("tier      " + unsupportedParts)
		if tmpl != nil {
			return errors.New("--config has no meaning on an eFuse-UDS part, which has no config zone to check against a template: run again without it. " +
				"If it is a secure element whose older firmware answers PROV_INFO with UNSUPPORTED, flash a current PROVISION=1 image first")
		}
		return provisionUDS(ctx, dev, mode, recordPath)
	}
	if err != nil {
		// The most common cause by far, and worth saying rather than making
		// someone infer it from "unknown command".
		return fmt.Errorf("%w (is this device running a PROVISION=1 image?)", err)
	}
	report(info)
	if tmpl == nil {
		return errors.New("--config is required on a secure-element part: the template is what the element is checked against")
	}

	switch mode {
	case "--dry-run":
		plan(tmpl, info)
	case "--verify":
		if err := verifyRecorded(ctx, dev, tmpl, info, recordPath); err != nil {
			return err
		}
		fmt.Println("verify: the part matches the template")
	case "--commit":
		if err := commitRecorded(ctx, dev, tmpl, info, recordPath); err != nil {
			return err
		}
		fmt.Println("commit: done. Run --verify before locking anything else.")
	default:
		return fmt.Errorf("unknown mode %q", mode)
	}
	return nil
}

// unsupportedParts names the two parts that answer PROV_INFO with UNSUPPORTED.
const unsupportedParts = "eFuse UDS, or a secure element whose older firmware answers UNSUPPORTED"

// readTier asks the part its tier with ProvInfo, a read. UNSUPPORTED is efuse,
// with no info and no error: the backend with no element answers it, and so does
// older firmware on an element, which passes the element's execution error
// through. So efuse picks the steps, and a text printed for it names both parts.
// An element's info comes back otherwise.
func readTier(ctx context.Context, dev *tfw.Device) (info *tfw.ElementInfo, efuse bool, err error) {
	info, err = dev.ProvInfo(ctx)
	if errors.Is(err, tfw.StatusErrUnsupported) {
		return nil, true, nil
	}
	return info, false, err
}

// provisionUDS runs mode's steps on a part that answers PROV_INFO with
// UNSUPPORTED.
func provisionUDS(ctx context.Context, dev *tfw.Device, mode, recordPath string) error {
	switch mode {
	case "--dry-run":
		return udsPlan(ctx, dev)
	case "--verify":
		if err := udsVerifyRecorded(ctx, dev, recordPath); err != nil {
			return err
		}
		fmt.Println("verify: the part holds " + deviceIDKeyOf + ", and its point is on P-256")
	case "--commit":
		if err := udsCommitRecorded(ctx, dev, recordPath); err != nil {
			return err
		}
		fmt.Println("commit: done. Run --verify before locking anything else.")
	default:
		return fmt.Errorf("unknown mode %q", mode)
	}
	return nil
}

func report(i *tfw.ElementInfo) {
	fmt.Println("tier      secure element")
	fmt.Printf("element   revision %s  serial %s\n",
		hex.EncodeToString(i.Revision[:]), hex.EncodeToString(i.Serial[:]))
	fmt.Printf("zones     config %s  data %s\n",
		lockWord(i.ConfigLocked), lockWord(i.DataLocked))
}

func lockWord(locked bool) string {
	if locked {
		return "LOCKED"
	}
	return "open"
}

// bakeFlagError reports a --bake-eeprom option passed to a wire mode, which
// would ignore it. Refused rather than ignored: `--commit --serial X` reads as
// "provision this identity", and an irreversible run that silently drops the
// identity it was handed is the one mistake this tool cannot undo.
type bakeFlagError struct {
	flag string
}

func (e *bakeFlagError) Error() string {
	return fmt.Sprintf("--%s belongs to --bake-eeprom; --dry-run/--verify/--commit do not use it", e.flag)
}

// setValue is a string flag's value that notes, as each value is set, whether
// it is empty: once the flags are parsed only a flag's last value is left.
type setValue struct {
	flag.Value
	onEmpty func()
}

func (v setValue) Set(s string) error {
	if s == "" {
		v.onEmpty()
	}
	return v.Value.Set(s)
}

// watchEmptyFlags has every string flag of fs watched while fs is parsed. The
// function it returns refuses the first one given an empty value, also when a
// later value replaced it. The checks on the parsed values read "" as a flag
// not given, so a --config "$TEMPLATE" with the variable unset would let a
// commit go on without a template. A flag of another type refuses "" itself.
func watchEmptyFlags(fs *flag.FlagSet) func() error {
	var err error
	fs.VisitAll(func(f *flag.Flag) {
		get, ok := f.Value.(flag.Getter)
		if !ok {
			return
		}
		if _, ok := get.Get().(string); !ok {
			return
		}
		f.Value = setValue{Value: f.Value, onEmpty: func() {
			if err == nil {
				err = fmt.Errorf("--%s was given an empty value: give it one, or leave the flag out", f.Name)
			}
		}}
	})
	return func() error { return err }
}

// unwatchFlags undoes watchEmptyFlags: PrintDefaults names a flag's type, and
// leaves out an empty default, only for the flag package's own values.
func unwatchFlags(fs *flag.FlagSet) {
	fs.VisitAll(func(f *flag.Flag) {
		if v, ok := f.Value.(setValue); ok {
			f.Value = v.Value
		}
	})
}

// rejectBakeFlags refuses any --bake-eeprom option set outside that mode.
func rejectBakeFlags(serialHex, hashHex, opKeyHex, outPath string) error {
	for _, f := range []struct{ name, value string }{
		{"serial", serialHex},
		{"pubkey-hash", hashHex},
		{"operator-pubkey", opKeyHex},
		{"out", outPath},
	} {
		if f.value != "" {
			return &bakeFlagError{flag: f.name}
		}
	}
	return nil
}

func fail(err error) {
	fmt.Fprintln(os.Stderr, "tfwprov:", err)
	os.Exit(1)
}
