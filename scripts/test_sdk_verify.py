# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""make sdk-verify refuses an in-house module in sdk/go's graph (make scripts-test).

A stub `go` first on PATH answers `go list -m all`, so each case chooses the
module graph the gate reads. No network, no Go toolchain.
"""
import os
import subprocess
import tempfile
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

STUB = """#!/bin/sh
[ "$*" = "list -m all" ] || exit 0
cat "$STUB_GO_MODULES"
exit "$STUB_GO_STATUS"
"""

# What sdk/go's graph holds today: itself and modules of other owners.
CLEAN = ["github.com/jeremyhahn/trusted-firmware/sdk/go",
         "github.com/stretchr/testify v1.11.1",
         "go.bug.st/serial v1.6.4"]


def sdk_verify(modules, status=0):
    with tempfile.TemporaryDirectory() as tmp:
        stub = os.path.join(tmp, "go")
        with open(stub, "w") as f:
            f.write(STUB)
        os.chmod(stub, 0o755)
        listed = os.path.join(tmp, "modules")
        with open(listed, "w") as f:
            f.write("".join(m + "\n" for m in modules))
        env = dict(os.environ, PATH=tmp + os.pathsep + os.environ["PATH"],
                   STUB_GO_MODULES=listed, STUB_GO_STATUS=str(status))
        return subprocess.run(["make", "--no-print-directory", "-C", REPO, "sdk-verify", "GO=go"],
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env,
                              check=False)


class SDKVerifyTest(unittest.TestCase):
    def test_a_graph_with_no_in_house_module_passes(self):
        r = sdk_verify(CLEAN)
        self.assertEqual(0, r.returncode, r.stdout)
        self.assertIn("Layer 0 invariant holds", r.stdout)

    def test_another_module_of_this_repository_passes(self):
        r = sdk_verify(CLEAN + ["github.com/jeremyhahn/trusted-firmware v0.5.2-alpha"])
        self.assertEqual(0, r.returncode, r.stdout)

    def test_every_in_house_module_is_refused_and_named(self):
        for module in ("github.com/jeremyhahn/go-xkms",
                       "github.com/jeremyhahn/xkey",
                       "github.com/jeremyhahn/quicbaas/sdk",
                       "github.com/JeremyHahn/go-xkms",
                       "github.com/jeremyhahn/trusted-firmware-application",
                       "github.com/automate-the-things/go-trusted-platform"):
            with self.subTest(module):
                r = sdk_verify(CLEAN + [module + " v0.1.0"])
                self.assertNotEqual(0, r.returncode, r.stdout)
                self.assertIn(module + "\n", r.stdout)
                self.assertIn("LAYER 0 VIOLATION", r.stdout)

    def test_a_replacement_is_refused_on_either_side(self):
        for line in ("example.com/codec v1.0.0 => github.com/jeremyhahn/go-codec v1.5.1",
                     "github.com/jeremyhahn/trusted-firmware v0.5.2 => github.com/jeremyhahn/go-codec v1.5.1",
                     "github.com/jeremyhahn/go-codec v1.5.1 => ../../../go-codec"):
            with self.subTest(line):
                r = sdk_verify(CLEAN + [line])
                self.assertNotEqual(0, r.returncode, r.stdout)
                self.assertIn("github.com/jeremyhahn/go-codec\n", r.stdout)

    def test_a_go_list_that_fails_is_not_a_clean_graph(self):
        for modules in ([], CLEAN):
            with self.subTest(modules=modules):
                r = sdk_verify(modules, status=1)
                self.assertNotEqual(0, r.returncode, r.stdout)
                self.assertIn("go list failed", r.stdout)
                self.assertNotIn("invariant holds", r.stdout)


if __name__ == "__main__":
    unittest.main()
