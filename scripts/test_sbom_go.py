#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""`make sbom-go` on the project's own Go modules, held to what `go list -deps`
says each one links. It runs once, with the real tools and no network; a tool or
a module cache that is missing fails the tests. Run: python3 scripts/test_sbom_go.py
"""

import json
import os
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# The name of each module's SBOM files, and the module's directory.
MODULES = {"sdk-go": "sdk/go", "xkms": "xkms",
           "test-integration-esp32": "test/integration/esp32"}
# One "path version" line for each package of another module.
MODULE_OF = ("{{with .Module}}{{if not .Main}}{{with .Replace}}{{if .Version}}{{.Path}} {{.Version}}"
             "{{else}}{{$.Module.Path}} {{$.Module.Version}}{{end}}{{else}}{{.Path}} {{.Version}}"
             "{{end}}{{end}}{{end}}")


def run(cmd, **kwargs):
    done = subprocess.run(cmd, capture_output=True, text=True, check=False, **kwargs)
    if done.returncode != 0:
        raise AssertionError(f"{cmd[0]}: rc={done.returncode}\n{done.stdout[-4000:]}{done.stderr[-4000:]}")
    return done.stdout


def make(*args):
    return run(["make", "-s", "--no-print-directory", "-C", ROOT, *args])


def make_value(var):
    return make("--eval", f"tfw-print-value: ; @echo '$({var})'", "tfw-print-value").strip()


def components(bom):
    return {(c["name"], c.get("version")) for c in bom["components"]}


class SbomGo(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        make("sbom-go", f"REL_DIR={tmp.name}")
        cls.dir = os.path.join(tmp.name, "sbom")
        cls.boms = {}
        for name in os.listdir(cls.dir):
            with open(os.path.join(cls.dir, name), encoding="utf-8") as f:
                cls.boms[name] = json.load(f)
        cls.env = dict(os.environ, GOPROXY="off", GOMODCACHE=make_value("DEPS_SEED_GOMODCACHE"))
        cls.tags = make_value("XKMS_TAGS").replace(" ", ",")

    def linked(self, directory, *flags):
        """The (path, version) of each module go list says the build of
        directory links, the standard library among them."""
        flags += (f"-tags={self.tags}",) if directory == "xkms" else ()
        out = run(["go", "list", "-mod=readonly", "-deps", *flags, "-f", MODULE_OF, "./..."],
                  cwd=os.path.join(ROOT, directory), env=self.env)
        return ({tuple(line.split()) for line in out.splitlines() if line}
                | {("std", run(["go", "env", "GOVERSION"], env=self.env).strip())})

    def test_each_module_gets_a_valid_bom(self):
        self.assertEqual(set(self.boms), {f"{n}{t}.cdx.json" for n in MODULES for t in ("", ".test")})
        for name, bom in self.boms.items():
            with self.subTest(name):
                run(["cyclonedx", "validate", "--fail-on-errors", "--input-version", "v1_6",
                     "--input-file", os.path.join(self.dir, name)])
                module = MODULES[name.split(".")[0]]
                self.assertEqual(bom["metadata"]["component"]["name"],
                                 f"github.com/jeremyhahn/trusted-firmware/{module}")
        serials = {bom["serialNumber"] for bom in self.boms.values()}
        self.assertEqual(len(serials), len(self.boms))

    def test_components_equal_the_modules_the_build_links(self):
        for name, directory in MODULES.items():
            with self.subTest(name):
                bom = self.boms[f"{name}.cdx.json"]
                self.assertEqual(components(bom), self.linked(directory))
                self.assertEqual({c["scope"] for c in bom["components"]}, {"required"})
                refs = {c["bom-ref"] for c in (*bom["components"], bom["metadata"]["component"])}
                self.assertEqual({d["ref"] for d in bom["dependencies"]}, refs)
                self.assertLessEqual({r for d in bom["dependencies"] for r in d.get("dependsOn", ())}, refs)

    def test_every_component_has_a_version(self):
        for name, bom in self.boms.items():
            with self.subTest(name):
                self.assertEqual([c["name"] for c in bom["components"] if not c.get("version")], [])

    def test_the_test_bom_adds_only_test_dependencies(self):
        for name, directory in MODULES.items():
            with self.subTest(name):
                bom = self.boms[f"{name}.test.cdx.json"]
                shipped = self.linked(directory)
                self.assertEqual(components(bom), self.linked(directory, "-test"))
                self.assertEqual({(c["name"], c["version"]) for c in bom["components"]
                                  if c["scope"] != "excluded"}, shipped)


if __name__ == "__main__":
    unittest.main()
