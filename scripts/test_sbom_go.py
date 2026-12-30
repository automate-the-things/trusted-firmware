#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""`make sbom-go` on the project's own Go modules, held to what `go list -deps`
says each one links. It runs once, with the real tools and no network; a tool or
a module cache that is missing fails the tests. Run: python3 scripts/test_sbom_go.py
"""

import contextlib
import io
import json
import os
import shutil
import subprocess
import tempfile
import unittest

import sbom_go

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# The name of each module's SBOM files, and the module's directory.
MODULES = {"sdk-go": "sdk/go", "xkms": "xkms",
           "test-integration-esp32": "test/integration/esp32"}
# One "path version" line for each package of another module, or the path alone
# when a directory replaces the module.
MODULE_OF = ("{{with .Module}}{{if not .Main}}{{with .Replace}}{{if .Version}}{{.Path}} {{.Version}}"
             "{{else}}{{$.Module.Path}}{{end}}{{else}}{{.Path}} {{.Version}}{{end}}{{end}}{{end}}")


def run(cmd, **kwargs):
    done = subprocess.run(cmd, capture_output=True, text=True, check=False, **kwargs)
    if done.returncode != 0:
        raise AssertionError(f"{cmd[0]}: rc={done.returncode}\n{done.stdout[-4000:]}{done.stderr[-4000:]}")
    return done.stdout


def make(*args, **kwargs):
    return run(["make", "-s", "--no-print-directory", "-C", ROOT, *args], **kwargs)


def make_value(var):
    return make("--eval", f"tfw-print-value: ; @echo '$({var})'", "tfw-print-value").strip()


def versions(components, linked):
    """The (name, version) of each component, with no version for the modules
    linked has none for: theirs is the commit's, if git can tell it."""
    unversioned = {path for path, version in linked if not version}
    return {(c["name"], "" if c["name"] in unversioned else c["version"]) for c in components}


class Command(unittest.TestCase):
    def test_a_go_that_is_not_there_is_refused_with_a_sentence(self):
        with tempfile.TemporaryDirectory() as tmp:
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                code = sbom_go.main(["sbom-go", "no-such-go", "sdk/go", os.path.join(tmp, "sdk-go")])
            self.assertEqual((code, err.getvalue()), (1, "sbom-go: sdk/go: there is no command no-such-go\n"))
            self.assertEqual(os.listdir(tmp), [])


class SbomGo(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        # The Go command under another name, so that a run of `go` from PATH shows.
        cls.go = os.path.join(tmp.name, "the-go")
        cls.path = os.path.join(tmp.name, "bin")
        os.mkdir(cls.path)
        for path, body in ((cls.go, f'exec "{shutil.which(make_value("GO"))}" "$@"'),
                           (os.path.join(cls.path, "go"), "echo go from PATH >&2; exit 1")):
            with open(path, "w", encoding="ascii") as f:
                f.write(f"#!/bin/sh\n{body}\n")
            os.chmod(path, 0o755)
        cls.make_go("sbom-go", f"REL_DIR={tmp.name}")
        cls.dir = os.path.join(tmp.name, "sbom")
        cls.boms = {}
        for name in os.listdir(cls.dir):
            with open(os.path.join(cls.dir, name), encoding="utf-8") as f:
                cls.boms[name] = json.load(f)
        cls.env = dict(os.environ, GOPROXY="off", GOMODCACHE=make_value("DEPS_SEED_GOMODCACHE"))
        cls.tags = make_value("XKMS_TAGS").replace(" ", ",")

    @classmethod
    def make_go(cls, *args):
        """make with GO naming the command, and a PATH whose own go fails."""
        # The module cache is found by `go env` when the image has none.
        cache = make_value("DEPS_SEED_GOMODCACHE")
        return make(*args, f"GO={cls.go}", f"DEPS_SEED_GOMODCACHE={cache}",
                    env=dict(os.environ, PATH=f"{cls.path}:{os.environ['PATH']}"))

    def linked(self, directory, *flags):
        """The (path, version) of each module go list says the build of
        directory links, the standard library among them."""
        flags += (f"-tags={self.tags}",) if directory == "xkms" else ()
        out = run([self.go, "list", "-mod=readonly", "-deps", *flags, "-f", MODULE_OF, "./..."],
                  cwd=os.path.join(ROOT, directory), env=self.env)
        return ({tuple(line.partition(" ")[::2]) for line in out.splitlines() if line}
                | {("std", run([self.go, "env", "GOVERSION"], env=self.env).strip())})

    def test_each_module_gets_a_valid_bom(self):
        self.assertEqual(set(self.boms), {f"{n}{t}.cdx.json" for n in MODULES for t in ("", ".test")})
        for name, bom in self.boms.items():
            with self.subTest(name):
                run(["cyclonedx", "validate", "--fail-on-errors", "--input-version", "v1_6",
                     "--input-file", os.path.join(self.dir, name)])
                module = MODULES[name.split(".")[0]]
                own = bom["metadata"]["component"]
                self.assertEqual(own["name"], f"github.com/jeremyhahn/trusted-firmware/{module}")
                # The tool detects no licence for these; scripts/sbom-components.json has it.
                self.assertEqual(own["licenses"], [{"expression": "AGPL-3.0-or-later OR LicenseRef-commercial"}])
                std, = (c for c in bom["components"] if c["name"] == "std")
                self.assertEqual(std["licenses"], [{"license": {"id": "BSD-3-Clause"}}])
        serials = {bom["serialNumber"] for bom in self.boms.values()}
        self.assertEqual(len(serials), len(self.boms))

    def test_components_equal_the_modules_the_build_links(self):
        for name, directory in MODULES.items():
            with self.subTest(name):
                bom = self.boms[f"{name}.cdx.json"]
                linked = self.linked(directory)
                self.assertEqual(versions(bom["components"], linked), linked)
                self.assertEqual({c["scope"] for c in bom["components"]}, {"required"})
                refs = {c["bom-ref"] for c in (*bom["components"], bom["metadata"]["component"])}
                self.assertEqual({d["ref"] for d in bom["dependencies"]}, refs)
                self.assertLessEqual({r for d in bom["dependencies"] for r in d.get("dependsOn", ())}, refs)

    def test_every_component_has_a_version(self):
        for name, bom in self.boms.items():
            with self.subTest(name):
                self.assertEqual([c["name"] for c in bom["components"] if not c.get("version")], [])
        # The tool gives a module replaced by a directory no version when git cannot tell it.
        bom = self.boms["test-integration-esp32.cdx.json"]
        path = "github.com/jeremyhahn/trusted-firmware/sdk/go"
        bare = [{k: v for k, v in c.items() if k != "version"} for c in bom["components"] if c["name"] == path]
        self.assertEqual(len(bare), 1)
        filled = sbom_go.trim({**bom, "components": bare}, {path: "v0.0.0"}, {path: "v0.0.0"})
        self.assertEqual(filled["components"][0]["version"], "v0.0.0")

    def test_the_test_bom_adds_only_test_dependencies(self):
        for name, directory in MODULES.items():
            with self.subTest(name):
                bom = self.boms[f"{name}.test.cdx.json"]
                linked, shipped = self.linked(directory, "-test"), self.linked(directory)
                self.assertEqual(versions(bom["components"], linked), linked)
                self.assertEqual(versions([c for c in bom["components"] if c["scope"] != "excluded"], shipped),
                                 shipped)


if __name__ == "__main__":
    unittest.main()
