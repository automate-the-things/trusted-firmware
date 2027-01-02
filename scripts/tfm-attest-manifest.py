#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Close TF-M's Initial Attestation service to the non-secure side (#1555;
# scripts/tfm-build.sh, scripts/tfm-measure.sh). Why:
# docs/manifest-device-layers/engineering.md, "MCUboot's measurements under
# TF-M".
#
# scripts/tfm-attest-manifest.py TFM OUT
#
# TFM is a TF-M checkout, read and never written. OUT gets two copies: the
# service's manifest with "non_secure_clients" false in place of true, and
# TF-M's manifest list naming that manifest. The path of the list goes to
# stdout, for -DTFM_MANIFEST_LIST.
#
# TF-M's tool reads a relative path of the list from the list's own directory,
# then from TF-M's root, so the copy holds the absolute path of each. A path
# that holds a variable stays: the tool expands it.
#
# Both files are changed as text, so everything but those fields stays as TF-M
# wrote it. A manifest that does not hold exactly one "non_secure_clients",
# set to true, stops the build, and so does a list that does not name the
# manifest exactly once: TF-M is then not the one this was read from.
import os
import re
import sys

LIST = os.path.join("tools", "tfm_manifest_list.yaml")
MANIFEST = "tfm_initial_attestation.yaml"
FIELD = "non_secure_clients"
OPEN = re.compile(r'("%s"\s*:\s*)true\b' % FIELD)
ENTRY = re.compile(r'("manifest"\s*:\s*")([^"]*)(")')


def die(msg):
    print(f"tfm-attest-manifest: {msg}", file=sys.stderr)
    sys.exit(1)


def read(path):
    try:
        with open(path, encoding="utf-8") as f:
            return f.read()
    except (OSError, UnicodeDecodeError) as e:
        die(f"cannot read {path}: {e}")


def substitute(pattern, change, text):
    """text with each match of pattern outside a comment line changed, and
    the number of matches."""
    count = 0
    lines = text.splitlines(keepends=True)
    for i, line in enumerate(lines):
        if not line.lstrip().startswith("#"):
            lines[i], n = pattern.subn(change, line)
            count += n
    return "".join(lines), count


def main(argv):
    if len(argv) != 3:
        die("usage: tfm-attest-manifest.py TFM OUT")
    tfm, out = os.path.realpath(argv[1]), os.path.realpath(argv[2])
    tools = os.path.dirname(os.path.join(tfm, LIST))
    copy = os.path.join(out, MANIFEST)
    if re.search(r'["\\$]', tfm + out):
        die(f"{tfm} or {out} holds a character the manifest list cannot name")
    originals = []

    def absolute(m):
        path = m.group(2)
        if "$" not in path:
            beside, root = (os.path.normpath(os.path.join(d, path)) for d in (tools, tfm))
            path = root if os.path.isfile(root) and not os.path.isfile(beside) else beside
        if os.path.basename(path) == MANIFEST:
            originals.append(path)
            path = copy
        return m.group(1) + path + m.group(3)

    listing, _ = substitute(ENTRY, absolute, read(os.path.join(tfm, LIST)))
    if len(originals) != 1:
        die(f"{LIST} names {MANIFEST} {len(originals)} times, not once")
    text = read(originals[0])
    closed, changed = substitute(OPEN, r"\1false", text)
    if changed != 1 or text.count(FIELD) != 1:
        die(f'{originals[0]} does not hold "{FIELD}": true exactly once')

    os.makedirs(out, exist_ok=True)
    for path, body in ((copy, closed), (os.path.join(out, os.path.basename(LIST)), listing)):
        with open(path, "w", encoding="utf-8") as f:
            f.write(body)
    print(path)


if __name__ == "__main__":
    main(sys.argv)
