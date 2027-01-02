#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Print the CycloneDX SBOM of one firmware image (make sbom-one).

The components are the vendored trees the image's .d files name, the compiler
and the C library. scripts/sbom-components.json says where the version of each
is pinned and which file shows its licence. A tree the table does not know, a
pin that cannot be read and a missing .d file are errors: no SBOM is printed.

With --build the image is one ESP-IDF, TF-M or OP-TEE links, and the components
are what the map of that link (GNU ld's -Map) places. The entry of an object or
an archive is the one whose "link_<build>" pattern matches it; --own is a
pattern of this repository's own code. An input no pattern matches is an error,
and so is a map that records no link. An ESP-IDF image compiles vendored trees
into our own archive: --ninja is its build directory, whose record of the files
each object read names those trees. An object of ours without one is an error.
The other builds have no such record, and their own code is not looked into.

With --all the components are every entry of the table (make licence-check),
those with scope "excluded" being used only to build or test. An entry with
"sbom": "sbom-go" is left out: it gives the licence of a Go module, which the
SBOMs of make sbom-go list.
"""

import argparse
import fnmatch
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


# A word, and the quotes around it.
WORD = r"""(["']?)([^\s,"'\\]+)\1"""


def pin(entry, key):
    """The one value the entry's pin file gives for key: "    <key>  <value>"
    or "## <key> <value>" in a manifest, "<key> <value>," in a VERSION line,
    "<key>=<value>" in a shell script, "<key> := <value>" in a makefile. Quotes
    around it are not part of it. A value of several words, or of none, is no
    version, and neither is one that "<key> += <value>" adds to."""
    text = read(entry["pin_file"])
    if "pin_section" in entry:
        text = "".join(section for section in re.split(r"(?m)^(?=## )", text)
                       if section.startswith(f"## {entry['pin_section']} "))
    name = re.escape(key)
    # After the value in a list: a comma, or a remark in parentheses.
    values = [value for _, value in re.findall(
        rf"(?m)(?:^|^    |^## |, ){name} +(?![+!?:]*=){WORD}(?=,|[ \t]*(?:\(.*)?$)", text)]
    assigned = [(how, re.fullmatch(rf"(?!#){WORD}(?:[ \t]+#.*|[ \t]*)", value)) for how, value in re.findall(
        rf"(?m)^[ \t]*{name}[ \t]*(\+|!|\?|:*)=[ \t]*(.*)$", text)]
    values += [value[2] for _, value in assigned if value]
    if any(how in ("+", "!") or not value for how, value in assigned):
        values = []
    if len(values) != 1:
        raise Refused(f"{entry['pin_file']} gives {len(values)} values of "
                      f"{key!r} for {entry['name']}, not one")
    return values[0]


def pinned(entry):
    """The entry's version, which the file it is also pinned in must repeat."""
    version = pin(entry, entry["version_key"])
    if "also_pinned" in entry:
        other = pin({**entry, "pin_file": entry["also_pinned"]}, entry["version_key"])
        if other != version:
            raise Refused(f"{entry['pin_file']} pins {entry['name']} {version}, {entry['also_pinned']} {other}")
    return version


def output(*command):
    """What a command prints, which is not nothing."""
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


def linked(table, files):
    """The components of the vendored trees that hold files."""
    known = {e["tree"]: e for e in table if "tree" in e}
    trees = {vendored_tree(f) for f in files} - {None}
    unknown = sorted(trees - known.keys())
    if unknown:
        raise Refused(f"{TABLE} has no entry for {', '.join(unknown)}")
    return [component(known[t], pinned(known[t])) for t in sorted(trees)]


def installed(package, dpkg_query):
    """The version of an installed package."""
    # dpkg-query answers for a removed package too.
    status, _, version = output(dpkg_query, "-W", "-f", "${db:Status-Status} ${Version}\n",
                                package).partition(" ")
    if status != "installed" or not version:
        raise Refused(f"the package {package} is not installed: {status}")
    return version


def packaged(entry, path, dpkg_query):
    """The entry's component, at the version of its package, which must own path."""
    # "<package>[:<architecture>]: <path>"
    owner = output(dpkg_query, "-S", os.path.realpath(path)).partition(": ")[0].partition(":")[0]
    if owner != entry["package"]:
        raise Refused(f"{path} is of the package {owner}, not {entry['package']}")
    return component(entry, installed(owner, dpkg_query))


def libc(table, name, cc, dpkg_query):
    """The C library's component, at the version of the package that owns the
    libc.a the compiler links."""
    entry = next((e for e in table if e["name"] == name and "package" in e), None)
    if entry is None:
        raise Refused(f"{TABLE} names no package for the C library {name}")
    archive = output(*cc, "-print-file-name=libc.a")
    if not os.path.isabs(archive):
        raise Refused(f"{cc[-1]} finds no libc.a")
    return packaged(entry, archive, dpkg_query)


def inputs(map_file):
    """What GNU ld's map places: the objects, and each "<archive>(<member>)".
    What it discarded stands before the memory map."""
    placed = read(map_file).partition("Linker script and memory map\n")[2]
    # " <section>  <address>  <size> <input>", the section on a line of its own where it is long.
    # The linker writes its padding, its stubs and the data of its script in the same form.
    found = {path for section, path in re.findall(
                 r"(?m)^ (\S.*?)\n? +0x[0-9a-f]+ +0x[0-9a-f]+ (\S.*)$", placed)
             if section != "*fill*" and not re.fullmatch(r"linker stubs|(BYTE|SHORT|LONG|S?QUAD) 0x.*", path)}
    if not found:
        raise Refused(f"{map_file} is no record of a link")
    return sorted(found)


def matches(path, pattern):
    """Whether pattern, of an object, an archive or "<archive>(<member>)", is the end of path."""
    return fnmatch.fnmatchcase("/" + path, "*/" + pattern + ("(*)" if pattern.endswith(".a") else ""))


def owned(table, args):
    """The entry of each input the map places, which is None for our own code."""
    owners = {p: e for e in table for p in e.get("link_" + args.build, "").split()}
    owners.update(dict.fromkeys(args.own))
    entries, unknown = {}, []
    for path in inputs(args.map):
        # A member's own pattern goes before its archive's, a longer one before a shorter.
        best = max((p for p in owners if matches(path, p)), key=lambda p: ("(" in p, len(p)), default=None)
        if best is None:
            unknown.append(path)
        else:
            entries[path] = owners[best]
    if unknown:
        raise Refused(f"{TABLE} has no link_{args.build} for {', '.join(unknown)}")
    return entries


def compiled(build, paths):
    """The files read to compile paths, each an "<archive>(<member>)" of build,
    the directory of a ninja build, relative to the repository."""
    build = os.path.join(ROOT, build)
    # "<object>: #deps <n>, deps mtime <t> (VALID)", a line for each file, and an empty line.
    records = [r.split("\n") for r in output("ninja", "-C", build, "-t", "deps").split("\n\n")]
    for path in paths:
        archive, _, member = path.rstrip(")").partition("(")
        directory = os.path.relpath(os.path.join(build, os.path.dirname(archive)), build)
        # The map gives no directory of a member, so each object of its name counts.
        found = [r for r in records if fnmatch.fnmatchcase(
            r[0], f"{glob.escape(directory)}/*/{glob.escape(member)}: #deps *")]
        if not found or not all(r[0].endswith(" (VALID)") for r in found):
            raise Refused(f"ninja has no valid record of what {path} was compiled from")
        yield from (os.path.relpath(os.path.join(build, f.strip()), ROOT) for r in found for f in r[1:])


def recorded(entries, dpkg_query):
    """The components of what the map places, but our own code."""
    found = {}
    for path, entry in entries.items():
        if entry:
            found.setdefault(entry["name"], (entry, set()))[1].add(path.partition("(")[0])
    for entry, paths in found.values():
        yield from ([packaged(entry, p, dpkg_query) for p in sorted(paths)][:1] if "package" in entry
                    else [component(entry, pinned(entry))])


def everything(table, dpkg_query):
    """The components of every entry that make sbom-go does not list."""
    for entry in table:
        if entry.get("sbom") != "sbom-go":
            version = (installed(entry["package"], dpkg_query) if "package" in entry
                       else pinned(entry))
            yield {**component(entry, version), "scope": entry.get("scope", "required")}


def image(table, args):
    """The components of one image."""
    cc = args.cc.split()
    compiler = {"type": "application", "name": os.path.basename(cc[-1]),
                "version": output(*cc, "-dumpversion")}
    files = [s for d in args.d_files for s in sources(d)]
    if args.build:
        entries = owned(table, args)
        if args.ninja:
            files += compiled(args.ninja, [path for path, entry in entries.items() if entry is None])
        rest = recorded(entries, args.dpkg_query)
    else:
        rest = [libc(table, args.libc, cc, args.dpkg_query)]
    return [*linked(table, files), compiler, *rest]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("name", "version", "source-commit", "dpkg-query"):
        parser.add_argument("--" + option, required=True)
    parser.add_argument("--all", action="store_true")
    parser.add_argument("--build", choices=("esp_idf", "tfm", "optee"))
    parser.add_argument("--map")
    parser.add_argument("--own", action="append", default=[], metavar="PATTERN")
    parser.add_argument("--ninja", metavar="DIR")
    parser.add_argument("--cc")
    parser.add_argument("--libc")
    parser.add_argument("d_files", nargs="*", metavar="FILE.d")
    args = parser.parse_args()
    given = {o for o in ("all", "build", "map", "own", "ninja", "cc", "libc", "d_files") if getattr(args, o)}
    if given - {"own", "ninja"} not in ({"all"}, {"build", "map", "cc"}, {"cc", "libc", "d_files"}) \
            or args.own and not args.build or bool(args.ninja) != (args.build == "esp_idf"):
        parser.error("give --all, or --cc with --libc and the .d files of an image, "
                     "or --cc with --build, --map and any --own, and --ninja where "
                     "the build is esp_idf")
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
