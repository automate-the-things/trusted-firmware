#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Print the CycloneDX SBOM of one firmware image (make sbom-one).

The components are the vendored trees the image's .d files name, the compiler
and the C library. scripts/sbom-components.json says where the version of each
is pinned and which file shows its licence. A tree the table does not know, a
pin that cannot be read and a missing .d file are errors: no SBOM is printed.
"""

import argparse
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TABLE = os.path.join(ROOT, "scripts", "sbom-components.json")


class Refused(Exception):
    """The image gets no SBOM, and why."""


def read(path):
    with open(os.path.join(ROOT, path), encoding="utf-8") as f:
        return f.read()


def sources(d_file):
    """The files a .d file of -MMD -MP names, relative to the repository."""
    text = read(d_file).replace("\\\n", " ")
    for word in re.findall(r"(?:\\.|\S)+", text):
        if not word.endswith(":"):
            path = re.sub(r"\\(.)", r"\1", word).replace("$$", "$")
            yield os.path.relpath(os.path.join(ROOT, path), ROOT)


def vendored_tree(source):
    """The directory under a third_party/ that holds source, or None."""
    match = re.match(r"(?:.*?/)?third_party/[^/]+", source)
    return match and match[0]


def pin(entry, key):
    """The one value the entry's pin file gives for key: "    <key>  <value>"
    or "## <key> <value>" in a manifest, "<key> <value>," in a VERSION line."""
    text = read(entry["pin_file"])
    if "pin_section" in entry:
        text = "".join(section for section in re.split(r"(?m)^(?=## )", text)
                       if section.startswith(f"## {entry['pin_section']} "))
    values = re.findall(rf"(?m)(?:^|^    |^## |, ){re.escape(key)} +([^\s,]+)", text)
    if len(values) != 1:
        raise Refused(f"{entry['pin_file']} gives {len(values)} values of "
                      f"{key!r} for {entry['name']}, not one")
    return values[0]


def output(*command):
    """The one line a command prints."""
    try:
        run = subprocess.run(command, capture_output=True, text=True, check=False)
    except OSError as e:
        raise Refused(f"cannot run {command[0]}: {e.strerror}") from e
    line = run.stdout.strip()
    if run.returncode != 0 or not line:
        raise Refused(f"{' '.join(command)} gave no version: {run.stderr.strip()}")
    return line


def component(entry, version):
    """The CycloneDX component of a table entry."""
    out = {"type": "library", "name": entry["name"], "version": version}
    if "licence" in entry:
        # "id" takes an SPDX identifier, which holds no space; other words are a "name".
        kind = "name" if " " in entry["licence"] else "id"
        out["licenses"] = [{"license": {kind: entry["licence"]}}]
    if "commit_key" in entry:
        out["pedigree"] = {"commits": [{"uid": pin(entry, entry["commit_key"])}]}
    return out


def linked(table, d_files):
    """The components of the vendored trees the .d files name."""
    known = {e["tree"]: e for e in table if "tree" in e}
    trees = {vendored_tree(s) for d in d_files for s in sources(d)} - {None}
    unknown = sorted(trees - known.keys())
    if unknown:
        raise Refused(f"{TABLE} has no entry for {', '.join(unknown)}")
    return [component(known[t], pin(known[t], known[t]["version_key"])) for t in sorted(trees)]


def libc(table, name, dpkg_query):
    """The C library's component, at the version of its installed package."""
    entry = next((e for e in table if e["name"] == name and "package" in e), None)
    if entry is None:
        raise Refused(f"{TABLE} names no package for the C library {name}")
    return component(entry, output(dpkg_query, "-W", "-f", "${Version}\n", entry["package"]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("name", "version", "source-commit", "cc", "libc", "dpkg-query"):
        parser.add_argument("--" + option, required=True)
    parser.add_argument("d_files", nargs="+", metavar="FILE.d")
    args = parser.parse_args()
    try:
        if not args.version or not args.source_commit:
            raise Refused("the image has no VERSION or no SOURCE_COMMIT")
        table = json.loads(read(TABLE))
        cc = args.cc.split()
        compiler = {"type": "application", "name": os.path.basename(cc[-1]),
                    "version": output(*cc, "-dumpversion")}
        bom = {
            "bomFormat": "CycloneDX", "specVersion": "1.6", "version": 1,
            "metadata": {"component": {
                "type": "firmware", "name": args.name, "version": args.version,
                "pedigree": {"commits": [{"uid": args.source_commit}]}}},
            "components": [*linked(table, args.d_files), compiler,
                           libc(table, args.libc, args.dpkg_query)],
        }
    except (Refused, OSError) as e:
        sys.exit(f"sbom: {args.name}: {e}")
    print(json.dumps(bom, indent=2))


if __name__ == "__main__":
    main()
