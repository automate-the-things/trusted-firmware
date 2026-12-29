#!/usr/bin/env python3
"""Check the licence of every component of CycloneDX SBOMs against an allowlist.

    licence_check.py <allowlist> <bom>...

The entry forms are described in docs/licence-allowlist. A component with scope
"excluded" is used only to build or test; any other scope, or none, is shipped.

- A shipped component passes on a licence line or its own exception line, and
  fails if a build-test line names it.
- A build or test component passes on a licence line or its own build-test line.
- A component with no licence fails, whatever the list says.

A component under several licences passes on licence lines only when each of
them is listed; its own line names them all, joined with " AND ". An expression
with OR or parentheses is not evaluated: it passes on the component's own line.

One line is printed per failure, then the totals:

    licence-check: FAIL <name>@<version> <licence or unknown> <shipped or build-test> <artifact>
    licence-check: <n> dependencies, <m> off the list

Exit 0: every component passes. Exit 1: at least one fails. Exit 2: the
allowlist is malformed, or an input is missing or is not a CycloneDX SBOM.
"""

import json
import os
import sys
from typing import NamedTuple

UNKNOWN = "unknown"


class Allowlist(NamedTuple):
    licences: set    # SPDX ids
    build_test: set  # (dependency, licence)
    exceptions: set  # (dependency, licence)


class Component(NamedTuple):
    name: str
    version: str
    licence: str
    shipped: bool


def read_allowlist(path):
    """Return the Allowlist in path; ValueError names a malformed line."""
    allow = Allowlist(set(), set(), set())
    with open(path, encoding="utf-8") as f:
        for n, line in enumerate(f, 1):
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            kind, _, rest = line.partition(" ")
            words = rest.split(maxsplit=1)
            fields = [field.strip() for field in rest.split("|")]
            if kind == "licence" and words and words[1:] in ([], ["file-level"]):
                allow.licences.add(words[0])
            elif kind == "build-test" and len(words) == 2:
                allow.build_test.add(tuple(words))
            elif kind == "exception" and len(fields) == 5 and all(fields):
                allow.exceptions.add(tuple(fields[:2]))
            else:
                raise ValueError(f"{path}:{n}: malformed entry: {line}")
    return allow


def licence_of(component):
    """Return the component's licences joined with " AND ", or UNKNOWN."""
    # cyclonedx-gomod writes a licence it detected under evidence.
    choices = (component.get("licenses")
               or component.get("evidence", {}).get("licenses") or [])
    names = []
    for choice in choices:
        licence = choice.get("license", {})
        names.append(choice.get("expression") or licence.get("id")
                     or licence.get("name"))
    return " AND ".join(names) if names and all(names) else UNKNOWN


def walk(components):
    """Yield a Component for each entry of components and those nested in it."""
    for c in components:
        name = "/".join(filter(None, [c.get("group"), c["name"]]))
        yield Component(name, c.get("version") or UNKNOWN, licence_of(c),
                        c.get("scope") != "excluded")
        yield from walk(c.get("components", []))


def read_bom(path):
    """Return the Components of the CycloneDX JSON file path."""
    try:
        with open(path, encoding="utf-8") as f:
            bom = json.load(f)
        if bom["bomFormat"] != "CycloneDX":
            raise ValueError("bomFormat is not CycloneDX")
        return list(walk(bom.get("components", [])))
    except (ValueError, KeyError, TypeError, AttributeError) as e:
        raise ValueError(f"{path}: not a CycloneDX JSON SBOM: {e}") from e


def passes(component, allow):
    if component.licence == UNKNOWN:
        return False
    marked = {name for name, _ in allow.build_test}
    if component.shipped and component.name in marked:
        return False
    if allow.licences.issuperset(component.licence.split(" AND ")):
        return True
    own = allow.exceptions if component.shipped else allow.build_test
    return (component.name, component.licence) in own


def main(argv):
    if len(argv) < 3:
        print(__doc__.strip().splitlines()[2].strip(), file=sys.stderr)
        return 2
    try:
        allow = read_allowlist(argv[1])
        boms = [(path, read_bom(path)) for path in argv[2:]]
    except (OSError, ValueError) as e:
        print(f"licence-check: {e}", file=sys.stderr)
        return 2
    seen, failed = set(), set()
    for path, components in boms:
        artifact = os.path.basename(path).removesuffix(".cdx.json")
        for c in components:
            dependency = f"{c.name}@{c.version}"
            seen.add(dependency)
            if not passes(c, allow):
                failed.add(dependency)
                scope = "shipped" if c.shipped else "build-test"
                print(f"licence-check: FAIL {dependency} {c.licence} {scope} {artifact}")
    print(f"licence-check: {len(seen)} dependencies, {len(failed)} off the list")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
