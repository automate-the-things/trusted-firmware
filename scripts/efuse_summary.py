#!/usr/bin/env python3
"""Read an `espefuse summary` text and compare two of them (#618 slice 7a).

Every ESP32 bench procedure takes `espefuse summary` before and after its
writes and checks that no eFuse moved. This script makes that check
mechanical. It reads text files only: it never runs esptool or espefuse and
never touches a board.

  efuse_summary.py parse SUMMARY      the fields, one per line
  efuse_summary.py diff BEFORE AFTER  exit 0 when no field differs, 1 and
                                      each changed field otherwise
  efuse_summary.py floor [--chip C] SUMMARY
                                      the secure-version (anti-rollback)
                                      field's value; "unknown", exit 1,
                                      for a chip whose field is not known
  efuse_summary.py hash SUMMARY       the file's SHA-256, for a record

The tool's banner (its version, the port, the connection progress dots, the
chip's MAC as the banner prints it) is not a field: only the table after
`=== Run "summary" command ===` is compared. A field whose name says MAC,
chip id, unique id, key block or digest, or that is one of the classic ESP32's
key blocks BLOCK1, BLOCK2 and BLOCK3, is reported by name only; its value is
never printed. A summary cut short (no table, no field, a field without its
value, a last line without its newline) is refused, never read as empty.
Exit 2 on a file that cannot be read or parsed.
"""

import argparse
import hashlib
import re
import sys
from collections import namedtuple

Field = namedtuple("Field", "name value protection hex")


class Summary(namedtuple("Summary", "chip fields")):
    """chip: "esp32p4" and the like, or None; fields: name -> Field, in file order."""


class SummaryError(Exception):
    pass


TABLE_HEADER = "EFUSE_NAME (Block) Description"
# The names whose values identify the part or hold a secret.
SENSITIVE = re.compile(r"MAC|CHIP_ID|UNIQUE_ID|BLOCK_KEY|KEY_BLOCK|DIGEST")
# The classic ESP32 names its key blocks (flash encryption key, secure boot
# key, user block) by the block alone: the whole name, so BLOCK0 stays shown.
SENSITIVE_NAMES = re.compile(r"BLOCK[123]")
HIDDEN = "(value not printed)"
# The field ESP-IDF's summary names the anti-rollback counter (secure version)
# by, per chip. A chip not named here has no floor this script will guess.
FLOOR_FIELDS = {"esp32c3": "SECURE_VERSION", "esp32p4": "SECURE_VERSION"}
UNKNOWN = "unknown"

_FIELD = re.compile(r"^([A-Z][A-Z0-9_]*) \((BLOCK\d+)\)(.*)$")
# "<meaningful value> <R/W> [(<hex>)]": the protection is the last word but the hex.
_VALUE = re.compile(r"^(.*?)\s+([R-]/[W-])(?:\s+\((0[xb][0-9a-fA-F]+)\))?\s*$")
_CHIP = re.compile(r"(?:Detecting chip type\.\.\.|Connected to|Chip type:|Chip is)\s+(ESP32[-A-Z0-9]*)")


def sensitive(name):
    return bool(SENSITIVE.search(name) or SENSITIVE_NAMES.fullmatch(name))


def _value(name, text):
    m = _VALUE.match(text.strip())
    if not m or not m.group(1).strip():
        raise SummaryError(f"{name}: value without its read/write protection (truncated?)")
    return Field(name, m.group(1).strip(), m.group(2), m.group(3))


def parse(text):
    """Parse a summary into a Summary; raise SummaryError on anything cut short."""
    if not text.endswith("\n"):
        raise SummaryError("the last line has no newline (truncated?)")
    chip, in_table, pending = None, False, None
    fields = {}

    def add(field):
        if field.name in fields:
            raise SummaryError(f"{field.name}: named twice")
        fields[field.name] = field

    for line in text.splitlines():
        if not in_table:
            m = _CHIP.search(line)
            if m and chip is None:
                chip = m.group(1).lower().replace("-", "")
            in_table = line.startswith(TABLE_HEADER)
            continue
        m = _FIELD.match(line)
        if m:
            if pending:
                raise SummaryError(f"{pending}: no value before the next field (truncated?)")
            name, rest = m.group(1), m.group(3)
            if " = " in rest:
                add(_value(name, rest.split(" = ", 1)[1]))
            else:
                pending = name
            continue
        stripped = line.strip()
        if pending and line[:1].isspace() and stripped.startswith("= "):
            add(_value(pending, stripped[2:]))
            pending = None
        # Anything else is a section title, a wrapped description or a note.
    if not in_table:
        raise SummaryError(f"no '{TABLE_HEADER}' table (not a summary, or truncated)")
    if pending:
        raise SummaryError(f"{pending}: no value (truncated?)")
    if not fields:
        raise SummaryError("no eFuse field in the table (truncated?)")
    return Summary(chip, fields)


def shown(field):
    """The field's value as printed: never the value of a sensitive field."""
    if sensitive(field.name):
        return f"{HIDDEN} {field.protection}"
    return f"{field.value} {field.protection}" + (f" ({field.hex})" if field.hex else "")


def diff(a, b):
    """One line per field that differs between two Summaries; [] when none does."""
    lines = []
    for name, fa in a.fields.items():
        fb = b.fields.get(name)
        if fb is None:
            lines.append(f"{name}: only in the first")
        elif fa != fb:
            if sensitive(name):
                lines.append(f"{name}: changed {HIDDEN}")
            else:
                lines.append(f"{name}: {shown(fa)} -> {shown(fb)}")
    lines += [f"{name}: only in the second" for name in b.fields if name not in a.fields]
    return lines


def floor(summary, chip=None):
    """The anti-rollback counter's value, or UNKNOWN when the chip's field name is not known."""
    chip = chip or summary.chip
    name = FLOOR_FIELDS.get(chip)
    if name is None:
        return UNKNOWN
    if name not in summary.fields:
        raise SummaryError(f"{chip}: no {name} field in the summary")
    return summary.fields[name].value


def read_bytes(path):
    """The file's bytes, once they parse as a whole summary."""
    try:
        with open(path, "rb") as f:
            data = f.read()
        return data, parse(data.decode("utf-8"))
    except (OSError, UnicodeDecodeError, SummaryError) as e:
        raise SummaryError(f"{path}: {e}") from e


def read(path):
    return read_bytes(path)[1]


def record_hash(path):
    """SHA-256 of the summary file as written, the hash a bench record quotes."""
    return hashlib.sha256(read_bytes(path)[0]).hexdigest()


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("parse").add_argument("summary")
    p = sub.add_parser("diff")
    p.add_argument("before")
    p.add_argument("after")
    p = sub.add_parser("floor")
    p.add_argument("--chip", help="the chip, when the summary's banner does not name it")
    p.add_argument("summary")
    sub.add_parser("hash").add_argument("summary")
    args = ap.parse_args(argv)
    try:
        if args.cmd == "parse":
            for field in read(args.summary).fields.values():
                print(f"{field.name} = {shown(field)}")
            return 0
        if args.cmd == "hash":
            print(f"{record_hash(args.summary)}  {args.summary}")
            return 0
        if args.cmd == "floor":
            summary = read(args.summary)
            value = floor(summary, args.chip)
            print(value)
            if value == UNKNOWN:
                chip = args.chip or summary.chip or "the chip (not named)"
                print(f"efuse_summary: no secure-version field known for {chip}", file=sys.stderr)
                return 1
            return 0
        lines = diff(read(args.before), read(args.after))
    except SummaryError as e:
        print(f"efuse_summary: {e}", file=sys.stderr)
        return 2
    for line in lines:
        print(line)
    return 1 if lines else 0


if __name__ == "__main__":
    sys.exit(main())
