#!/usr/bin/env python3
"""public_surfaces_check: docs/public-surface-stability/engineering.md and the code agree.

    python3 scripts/public_surfaces_check.py [ROOT]

Every row of the surfaces table names its version source as
`path:SYMBOL = value` (a C #define or a Go constant) or `path = value` (a file
whose whole content is the version), or says "none". The check fails when a
named symbol is missing or holds another value, when a backticked path in the
row does not exist, when a row names no version source and does not say
"none", or when a surface issue #1547 lists has no row or more than one.
"""

import os
import re
import sys

PAGE = "docs/public-surface-stability/engineering.md"

# The surfaces issue #1547 lists: each must be the whole Surface cell of
# exactly one row, so that deleting any one row of the table fails the check.
REQUIRED = (
    "Wire protocol: frame format",
    "Wire protocol: command ids",
    "Wire protocol: status codes",
    "Go SDK exported API",
    "xkms adapter exported API",
    "`tfwctl` verbs, flags and output",
    "Image trailer",
    "Signed manifest subset an image carries (SUIT)",
    "Provisioning record",
    "Persistent layout: EEPROM platform block",
    "Persistent layout: EEPROM network configuration",
    "Persistent layout: EEPROM boot records (confirm, update request, auth)",
    "Persistent layout: the external store",
    "Attestation evidence: ATTEST response",
    "Attestation evidence: alias certificate",
    "Attestation evidence: UCCS claims",
    "Attestation evidence: DICE PSA token (TF-M)",
)

SOURCE = re.compile(r"`([\w./-]+)(?::(\w+))? = ([^`]+)`")
PATH = re.compile(r"`([\w-]+(?:/[\w.-]+)+|[\w-]+\.[a-z]+)`")
INT_SUFFIX = re.compile(r"^(0[xX][0-9a-fA-F]+|\d+)[uUlL]*$")


class CheckError(Exception):
    pass


def rows(text):
    """The surfaces table's rows, each a list of its cells."""
    out = []
    in_table = False
    for line in text.splitlines():
        if line.startswith("| Surface |"):
            in_table = True
            continue
        if in_table:
            if not line.startswith("|"):
                break
            if line.startswith("|---"):
                continue
            out.append([c.strip() for c in line.strip().strip("|").split("|")])
    return out


def normalise(value):
    """An integer literal as an int (C suffixes dropped), anything else as text."""
    value = value.strip()
    m = INT_SUFFIX.match(value)
    if m:
        return int(m.group(1), 0)
    if len(value) >= 2 and value[0] == value[-1] == '"':
        return value[1:-1]
    return value


def symbol_value(path, symbol, content):
    """The value SYMBOL holds in a C header or a Go file, or None."""
    if path.endswith((".h", ".c", ".def")):
        m = re.search(r"^\s*#\s*define\s+" + re.escape(symbol) + r"\s+(\S+)", content, re.M)
    elif path.endswith(".go"):
        m = re.search(r"^\s*(?:const\s+)?" + re.escape(symbol) +
                      r"(?:\s+\w+)?\s*=\s*(\"[^\"]*\"|[^\s/]+)", content, re.M)
    else:
        raise CheckError("%s: no rule to read %s from this kind of file" % (path, symbol))
    return normalise(m.group(1)) if m else None


def check(root):
    """The list of disagreements between the page and the code, empty when none."""
    page = os.path.join(root, PAGE)
    if not os.path.isfile(page):
        raise CheckError("%s does not exist" % PAGE)
    with open(page, encoding="utf-8") as f:
        table = rows(f.read())
    if not table:
        raise CheckError("%s has no surfaces table" % PAGE)
    errors = []
    for need in REQUIRED:
        n = sum(1 for r in table if r[0] == need)
        if n == 0:
            errors.append("no row for the surface %r" % need)
        elif n > 1:
            errors.append("%d rows for the surface %r, want one" % (n, need))
    for r in table:
        if len(r) != 4:
            errors.append("row %r: %d cells, want 4" % (r[0], len(r)))
            continue
        surface, defined, source, guard = r
        for cell in (defined, source, guard):
            for p in PATH.findall(cell):
                if not os.path.exists(os.path.join(root, p)):
                    errors.append("%s: %s does not exist" % (surface, p))
        found = SOURCE.findall(source)
        if not found and not source.startswith("none"):
            errors.append("%s: names no version source and does not say none" % surface)
        for path, symbol, want in found:
            full = os.path.join(root, path)
            if not os.path.isfile(full):
                errors.append("%s: %s does not exist" % (surface, path))
                continue
            with open(full, encoding="utf-8") as f:
                content = f.read()
            if symbol:
                got = symbol_value(path, symbol, content)
                if got is None:
                    errors.append("%s: %s defines no %s" % (surface, path, symbol))
                    continue
            else:
                got = normalise(content)
            if got != normalise(want):
                errors.append("%s: %s%s is %r, the table says %r" %
                              (surface, path, ":" + symbol if symbol else "", got, want.strip()))
    return errors


def main(argv):
    root = argv[1] if len(argv) > 1 else os.getcwd()
    try:
        errors = check(root)
    except CheckError as e:
        print("public-surfaces-check: %s" % e)
        return 1
    for e in errors:
        print("public-surfaces-check: %s" % e)
    if errors:
        print("public-surfaces-check: %d failure(s); change the version in the code and in %s together"
              % (len(errors), PAGE))
        return 1
    print("public-surfaces-check: %s agrees with the code" % PAGE)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
