#!/usr/bin/env python3
"""spec-roadmap-check.py v1 [DIR]: the agreement check between a project's
docs/SPEC.md and ROADMAP.md, and between its docs/ folders and the two pages
that list them, in CI.

The lint job of ci.yml runs it on every pull request and push. It reads the
checkout at DIR (default: the current directory), and needs no token and no
network. The rule is handbook roadmap.md §2a and project-spec.md §5: the
features named across ROADMAP.md's Complete, Now, Next, Later and Future
sections are exactly the features in SPEC.md's `## Features` table, each in
the section its status names:

  shipped -> Complete; in progress -> Now or Next; planned -> Later;
  future -> Future.

A feature named in more than one SPEC row fails, whatever the statuses, so a
merge that leaves two rows cannot hide one behind the other.

Every folder under docs/ is linked from docs/README.md, and every feature
folder, which is each one CROSS_CUTTING does not name, is in a row of SPEC.md's
`## Features` table as `docs/<feature>/` (row docs-match-main).

Prints PASS, or FAIL with one ::error line per mismatch, and exits 1 on any
mismatch or a missing file. testdata/spec-roadmap-check-tests.py holds the
cases of the SPEC and ROADMAP agreement, test_spec_roadmap_check.py those of
the folders.
"""
import os
import re
import sys

SECTIONS = {"shipped": {"Complete"}, "in progress": {"Now", "Next"}, "planned": {"Later"}, "future": {"Future"}}
ROADMAP_SECTIONS = {"Complete", "Now", "Next", "Later", "Future"}
# The docs/ folders that belong to no one feature, so to no SPEC row, and why.
CROSS_CUTTING = {
    "attestation": "the evaluation of a library the firmware does not use",
    "development": "how every feature is built, tested, reviewed and released",
    "plans": "the slices of rows, each of which has its own folder",
    "reference": "copies of the standards and vendor documents the code cites",
    "security": "the threat model and the fuse reference, which hold for every feature",
    "stack": "where the project sits between the ones above and below it",
}


def spec_features(text, dups=None):
    feats, in_sec, in_table = {}, False, False
    for line in text.splitlines():
        if line.startswith("## "):
            in_sec, in_table = line.strip() == "## Features", False
            continue
        if not in_sec:
            continue
        cells = [c.strip() for c in line.strip().strip("|").split("|")] if line.lstrip().startswith("|") else None
        if cells is None:
            in_table = False
            continue
        if cells[:2] == ["Feature", "Status"]:
            in_table = True
            continue
        if in_table and not re.fullmatch(r"[-: ]*", "".join(cells)):
            st = cells[1].lower() if len(cells) > 1 else ""
            if cells[0] in feats and dups is not None:
                dups.append(f"SPEC '{cells[0]}' has more than one row ({feats[cells[0]]}, {st})")
            feats[cells[0]] = st
    return feats


def roadmap_features(text):
    found, sec = {}, None
    for line in text.splitlines():
        if line.startswith("## "):
            sec = line[3:].strip()
            continue
        m = re.match(r"\s*- \*\*(.+?)\*\*", line)
        if m and sec in ROADMAP_SECTIONS:
            found.setdefault(m.group(1).strip(), set()).add(sec)
    return found


def check(spec, roadmap):
    if spec is None or roadmap is None:
        return ["missing " + " and ".join(n for n, t in (("docs/SPEC.md", spec), ("ROADMAP.md", roadmap)) if t is None)]
    errs = []
    feats, rm = spec_features(spec, errs), roadmap_features(roadmap)
    if not feats:
        errs.append("SPEC.md has no `## Features` table with a `| Feature | Status |` header")
    for f, st in feats.items():
        if st not in SECTIONS:
            errs.append(f"SPEC '{f}': status '{st}' is not shipped, in progress, planned or future")
        elif f not in rm:
            errs.append(f"SPEC '{f}' ({st}) is in no ROADMAP section")
        elif rm[f] - SECTIONS[st]:
            errs.append(f"SPEC '{f}' ({st}) appears in ROADMAP {', '.join(sorted(rm[f] - SECTIONS[st]))}")
    for f in rm:
        if f not in feats:
            errs.append(f"ROADMAP names '{f}', which is not a SPEC feature")
    return errs


def feature_rows(spec):
    """The lines of the `## Features` table, whose cells name the folders."""
    section = re.search(r"^## Features[ \t]*$(.*?)(?=^## |\Z)", spec, re.M | re.S)
    return [l for l in section.group(1).splitlines() if l.lstrip().startswith("|")] if section else []


def check_folders(folders, readme, spec):
    if folders and readme is None:
        return ["missing docs/README.md"]
    rows = "\n".join(feature_rows(spec or ""))
    errs = []
    for f in folders:
        if f"]({f}/" not in readme:
            errs.append(f"docs/{f}/ is not linked from docs/README.md")
        if f not in CROSS_CUTTING and f"docs/{f}/" not in rows:
            errs.append(f"docs/{f}/ is in no row of docs/SPEC.md")
    return errs


def doc_folders(root):
    docs = os.path.join(root, "docs")
    return sorted(e.name for e in os.scandir(docs) if e.is_dir()) if os.path.isdir(docs) else []


def read(root, path):
    p = os.path.join(root, path)
    if not os.path.isfile(p):
        return None
    with open(p, encoding="utf-8") as f:
        return f.read()


def main(argv):
    root = argv[0] if argv else "."
    spec = read(root, "docs/SPEC.md")
    errs = [f"SPEC/ROADMAP agreement (handbook roadmap.md §2a): {e}" for e in check(spec, read(root, "ROADMAP.md"))]
    errs += [f"docs folders (docs-match-main): {e}"
             for e in check_folders(doc_folders(root), read(root, "docs/README.md"), spec)]
    if not errs:
        print("spec-roadmap-check: PASS (docs/SPEC.md and ROADMAP.md agree, and both docs/ lists are complete)")
        return 0
    print(f"spec-roadmap-check: FAIL, {len(errs)} mismatch(es)")
    for e in errs:
        print(f"::error::{e}")
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
