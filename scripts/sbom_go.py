#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Write the CycloneDX SBOMs of one Go module (`make sbom-go`).

    sbom_go.py <go command> <module directory> <output prefix>

<prefix>.cdx.json lists the modules the module's packages link, and
<prefix>.test.cdx.json those its tests link too, with scope "excluded" on a
module that only the tests link.

`cyclonedx-gomod mod -test` finds the components, with their hashes and
licences. It asks `go mod why`, which ignores build tags, and so lists modules
no build links; and it marks a linked module as test-only when the shortest
import path to it runs through a test. `go list -deps` therefore decides which
components each file keeps, and their scope. A linked module the tool did not
list is an error. scripts/sbom-components.json gives the licence of a module
that the tool detects none for.

`cyclonedx validate` checks both files before either has its name, and a run
that fails leaves neither. The caller sets GOFLAGS, GOPROXY and GOMODCACHE.
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import uuid

import sbom_firmware

SPEC_VERSION = "1.6"
# One "path version" line for each package of another module: the replacement's,
# unless it is a directory, which has no version of its own.
MODULE_OF = ("{{with .Module}}{{if not .Main}}{{if and .Replace .Replace.Version}}"
             "{{.Replace.Path}} {{.Replace.Version}}{{else}}{{.Path}} {{.Version}}{{end}}{{end}}{{end}}")


def linked(go, module, *flags):
    """{path: version} of the modules that the packages of module link."""
    out = subprocess.run([go, "list", "-deps", *flags, "-f", MODULE_OF, "./..."],
                         cwd=module, stdout=subprocess.PIPE, text=True, check=True).stdout
    return dict(line.split() for line in out.splitlines() if line)


def licensed(component):
    """Return component with the licence the table gives, unless the tool detected one."""
    if component.get("licenses") or component.get("evidence", {}).get("licenses"):
        return component
    table = json.loads(sbom_firmware.read(sbom_firmware.TABLE))
    return next(({**component, "licenses": sbom_firmware.licences(entry["licence"])} for entry in table
                 if entry.get("sbom") == "sbom-go" and entry["name"] == component["name"]), component)


def trim(bom, keep, shipped):
    """Return bom with the standard library and the modules of keep alone, and
    scope "excluded" on each that is not in shipped."""
    missing = keep.keys() - {c["name"] for c in bom["components"]}
    if missing:
        raise ValueError(f"cyclonedx-gomod lists no {', '.join(sorted(missing))}")
    kept = []
    for c in bom["components"]:
        if c["name"] == "std" or c["name"] in keep:
            scope = "required" if c["name"] == "std" or c["name"] in shipped else "excluded"
            # The tool takes the version of a module replaced by a directory from git, and
            # gives none when it cannot.
            kept.append(licensed({**c, "version": c.get("version") or keep[c["name"]], "scope": scope}))
    # An edge to a component left out goes with it, so the graph is not guaranteed
    # to reach every component that is linked: it is not transitively complete.
    refs = {c["bom-ref"] for c in (*kept, bom["metadata"]["component"])}
    dependencies = [{**d, "dependsOn": [r for r in d.get("dependsOn", ()) if r in refs]}
                    for d in bom["dependencies"] if d["ref"] in refs]
    metadata = {**bom["metadata"], "component": licensed(bom["metadata"]["component"])}
    return {**bom, "serialNumber": f"urn:uuid:{uuid.uuid4()}", "metadata": metadata,
            "components": kept, "dependencies": dependencies}


def write_sboms(go, module, prefix):
    names = [f"{prefix}.cdx.json", f"{prefix}.test.cdx.json"]
    for name in names:
        if os.path.lexists(name):
            os.remove(name)
    command = shutil.which(go)
    if command is None:
        raise ValueError(f"there is no command {go}")
    shipped, tested = linked(go, module), linked(go, module, "-test")
    outdir = os.path.dirname(os.path.abspath(prefix))
    os.makedirs(outdir, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=outdir, prefix=".sbom-go.") as tmp:
        found = os.path.join(tmp, "found.json")
        # The tool runs the first `go` of PATH.
        os.symlink(os.path.abspath(command), os.path.join(tmp, "go"))
        subprocess.run(["cyclonedx-gomod", "mod", "-json", "-licenses", "-std", "-test",
                        "-output-version", SPEC_VERSION, "-output", found, module], check=True,
                       env={**os.environ, "PATH": f"{tmp}:{os.environ['PATH']}"})
        with open(found, encoding="utf-8") as f:
            bom = json.load(f)
        checked = []
        for name, keep in zip(names, (shipped, tested)):
            path = os.path.join(tmp, os.path.basename(name))
            with open(path, "w", encoding="utf-8") as f:
                json.dump(trim(bom, keep, shipped), f, indent=2)
                f.write("\n")
            # Without --fail-on-errors it exits 0 on an invalid file.
            subprocess.run(["cyclonedx", "validate", "--fail-on-errors", "--input-format", "json",
                            "--input-version", "v" + SPEC_VERSION.replace(".", "_"),
                            "--input-file", path], stdout=sys.stderr, check=True)
            checked.append((path, name))
        for path, name in checked:
            os.replace(path, name)
            print(f"sbom-go: {name}")


def main(argv):
    if len(argv) != 4:
        print(__doc__.strip().splitlines()[2].strip(), file=sys.stderr)
        return 2
    try:
        write_sboms(*argv[1:])
    except (OSError, ValueError, subprocess.CalledProcessError) as e:
        print(f"sbom-go: {argv[2]}: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
