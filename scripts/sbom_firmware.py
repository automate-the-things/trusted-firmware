#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Print the CycloneDX SBOM of one firmware image (make sbom-one).

The components are the vendored trees the image's .d files name, the compiler
and the C library. scripts/sbom-components.json says where the version of each
is pinned and which file shows its licence. A tree the table does not know, a
pin that cannot be read and a missing .d file are errors: no SBOM is printed.

With --all the components are every entry of the table (make licence-check),
those with scope "excluded" being used only to build or test. An entry with
"sbom": "sbom-go" is left out: it gives the licence of a Go module, which the
SBOMs of make sbom-go list.
"""

import argparse
import glob
import hashlib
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
    or "## <key> <value>" in a manifest, "<key> <value>," in a VERSION line,
    "<key>=<value>" in a shell script, "<key> := <value>" in a makefile. Quotes
    around it are not part of it, and "<key> += <value>" gives only a part."""
    text = read(entry["pin_file"])
    if "pin_section" in entry:
        text = "".join(section for section in re.split(r"(?m)^(?=## )", text)
                       if section.startswith(f"## {entry['pin_section']} "))
    values = [value for _, value in re.findall(
        rf"""(?m)(?:^|^    |^## |, ){re.escape(key)}(?: *(?::*|\?)=[ \t]*| +(?![+!]=))(["']?)([^\s,"']+)\1(?=[\s,]|$)""", text)]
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
        raise Refused(f"{' '.join(command)} gave no answer: {run.stderr.strip()}")
    return line


def licences(licence):
    """The CycloneDX "licenses" of a table entry's licence."""
    if re.search(r" (AND|OR|WITH) |^LicenseRef-", licence):
        return [{"expression": licence}]
    # "id" takes an SPDX identifier, which holds no space; other words are a "name".
    return [{"license": {"name" if " " in licence else "id": licence}}]


def component(entry, version):
    """The CycloneDX component of a table entry."""
    out = {"type": "library", "name": entry["name"], "version": version}
    if "licence" in entry:
        out["licenses"] = licences(entry["licence"])
    if "commit_key" in entry:
        out["pedigree"] = {"commits": [{"uid": pin(entry, entry["commit_key"])}]}
    if "tree" in entry:
        patches = sorted(glob.glob(f"{entry['tree']}/patches/*.patch", root_dir=ROOT))
        if patches:
            out.setdefault("pedigree", {})["patches"] = [
                {"type": "unofficial", "diff": {"url": p}} for p in patches]
        # The pin file holds the SHA-256 of the vendored files.
        with open(os.path.join(ROOT, entry["pin_file"]), "rb") as f:
            digest = hashlib.sha256(f.read()).hexdigest()
        out["externalReferences"] = [{"type": "other", "url": entry["pin_file"],
                                      "hashes": [{"alg": "SHA-256", "content": digest}]}]
    return out


def linked(table, d_files):
    """The components of the vendored trees the .d files name."""
    known = {e["tree"]: e for e in table if "tree" in e}
    trees = {vendored_tree(s) for d in d_files for s in sources(d)} - {None}
    unknown = sorted(trees - known.keys())
    if unknown:
        raise Refused(f"{TABLE} has no entry for {', '.join(unknown)}")
    return [component(known[t], pin(known[t], known[t]["version_key"])) for t in sorted(trees)]


def installed(package, dpkg_query):
    """The version of an installed package."""
    # dpkg-query answers for a removed package too.
    status, _, version = output(dpkg_query, "-W", "-f", "${db:Status-Status} ${Version}\n",
                                package).partition(" ")
    if status != "installed" or not version:
        raise Refused(f"the package {package} is not installed: {status}")
    return version


def libc(table, name, cc, dpkg_query):
    """The C library's component, at the version of the package that owns the
    libc.a the compiler links."""
    entry = next((e for e in table if e["name"] == name and "package" in e), None)
    if entry is None:
        raise Refused(f"{TABLE} names no package for the C library {name}")
    archive = output(*cc, "-print-file-name=libc.a")
    if not os.path.isabs(archive):
        raise Refused(f"{cc[-1]} finds no libc.a")
    # "<package>[:<architecture>]: <path>"
    owner = output(dpkg_query, "-S", os.path.realpath(archive)).partition(": ")[0].partition(":")[0]
    if owner != entry["package"]:
        raise Refused(f"{archive} is of the package {owner}, not {entry['package']}")
    return component(entry, installed(owner, dpkg_query))


def everything(table, dpkg_query):
    """The components of every entry that make sbom-go does not list."""
    for entry in table:
        if entry.get("sbom") != "sbom-go":
            version = (installed(entry["package"], dpkg_query) if "package" in entry
                       else pin(entry, entry["version_key"]))
            yield {**component(entry, version), "scope": entry.get("scope", "required")}


def image(table, args):
    """The components of one image."""
    cc = args.cc.split()
    compiler = {"type": "application", "name": os.path.basename(cc[-1]),
                "version": output(*cc, "-dumpversion")}
    return [*linked(table, args.d_files), compiler, libc(table, args.libc, cc, args.dpkg_query)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("name", "version", "source-commit", "dpkg-query"):
        parser.add_argument("--" + option, required=True)
    parser.add_argument("--all", action="store_true")
    parser.add_argument("--cc")
    parser.add_argument("--libc")
    parser.add_argument("d_files", nargs="*", metavar="FILE.d")
    args = parser.parse_args()
    of_image = (args.cc, args.libc, args.d_files)
    if any(of_image) if args.all else not all(of_image):
        parser.error("give either --all, or --cc, --libc and the .d files of an image")
    try:
        if not args.version or not args.source_commit:
            raise Refused("the image has no VERSION or no SOURCE_COMMIT")
        table = json.loads(read(TABLE))
        bom = {
            "bomFormat": "CycloneDX", "specVersion": "1.6", "version": 1,
            "metadata": {"component": {
                "type": "firmware", "name": args.name, "version": args.version,
                "pedigree": {"commits": [{"uid": args.source_commit}]}}},
            "components": list(everything(table, args.dpkg_query)) if args.all else image(table, args),
        }
    except (Refused, OSError) as e:
        sys.exit(f"sbom: {args.name}: {e}")
    print(json.dumps(bom, indent=2))


if __name__ == "__main__":
    main()
