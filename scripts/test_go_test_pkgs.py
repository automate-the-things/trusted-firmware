# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""GO_TEST_PKGS and GO_LINT_PKGS select the packages of the Go unit, coverage and lint targets.

make runs the targets with `go`, `golangci-lint` and `gosec` stubs on PATH (no Go toolchain), which
record every `go test` and `golangci-lint run` command line and the module it ran from. Unset (and
./...) gives today's commands; two packages in two modules run only those two, each from its module;
GO_LINT_PKGS overrides GO_TEST_PKGS for lint.
"""

import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

GO_STUB = r'''#!/usr/bin/env python3
import os, sys
args = sys.argv[1:]
mod = os.path.relpath(os.getcwd(), os.environ["STUB_ROOT"])
def log(line):
    with open(os.environ["STUB_LOG"], "a") as f:
        f.write(mod + ": " + line + "\n")
if args[:1] == ["list"]:
    pkgs = [a for i, a in enumerate(args) if i > 0 and not a.startswith("-") and args[i - 1] != "-tags"]
    for p in pkgs:
        if p == "./...":
            print("example.test/" + mod + "/a")
            print("example.test/" + mod + "/e2e")
        else:
            print("example.test/" + mod + ("/" + p[2:] if p.startswith("./") else ""))
elif args[:1] == ["test"]:
    log("go " + " ".join(args))
    print("ok  \texample.test\t0.1s\tcoverage: 95.0% of statements")
elif args[:2] == ["tool", "cover"]:
    print("total:\t(statements)\t95.0%")
'''

LINT_STUB = r'''#!/usr/bin/env python3
import os, sys
mod = os.path.relpath(os.getcwd(), os.environ["STUB_ROOT"])
args = [a.replace(os.environ["STUB_ROOT"] + "/", "") for a in sys.argv[1:]]
with open(os.environ["STUB_LOG"], "a") as f:
    f.write(mod + ": golangci-lint " + " ".join(args) + "\n")
'''

# The prerequisites the targets build first (simulators, evidence): not remade here.
PREREQS = ["tfwsim", "tfwsim-atecc608a", "tfwsim-auto", "tfwsim-app-example", "tfwsim-prov",
           "tfwsim-otaboot", "tfwsim-manifest", "dice-psa-evidence"]
TARGETS = ["sdk-test", "sdk-coverage", "xkms-test", "xkms-coverage", "go-golangci", "xkms-security"]

CFG = ".golangci.yml"

# Today's commands, before GO_TEST_PKGS: every package of every module.
TODAY = [
    "sdk/go: go test -count=1 -tags tfwsim ./...",
    "sdk/go: go test -count=1 -coverprofile=../../coverage/sdk.out ./...",
    "xkms: go test -count=1 -tags codec_json,tfwsim example.test/xkms/a",
    "xkms: go test -count=1 -tags codec_json -coverprofile=../coverage/xkms.out example.test/xkms/a",
    f"sdk/go: golangci-lint run --config {CFG} ./...",
    f"test/integration/esp32: golangci-lint run --config {CFG} ./...",
    f"sdk/go: golangci-lint run --config {CFG} --build-tags tfwsim ./...",
    f"xkms: golangci-lint run --config {CFG} --build-tags codec_json ./...",
]


class GoTestPkgsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp)
        self.bin = os.path.join(self.tmp, "bin")
        os.mkdir(self.bin)
        for name, body in (("go", GO_STUB), ("golangci-lint", LINT_STUB), ("gosec", "#!/bin/sh\n")):
            path = os.path.join(self.bin, name)
            with open(path, "w") as f:
                f.write(body)
            os.chmod(path, 0o755)

    def run_make(self, *assign):
        log = os.path.join(self.tmp, "log")
        if os.path.exists(log):
            os.remove(log)
        env = {k: v for k, v in os.environ.items()
               if k not in ("MAKEFLAGS", "MFLAGS", "MAKEOVERRIDES", "MAKELEVEL", "GO_BUILD_TAGS",
                            "GO_TEST_PKGS", "GO_LINT_PKGS", "XKMS_TAGS")}
        env.update(PATH=self.bin + os.pathsep + env.get("PATH", ""), STUB_LOG=log, STUB_ROOT=ROOT)
        cmd = ["make", "-C", ROOT, "--no-print-directory", "GO=" + os.path.join(self.bin, "go")]
        cmd += [a for p in PREREQS for a in ("-o", p)] + list(assign)
        out = ""
        for target in TARGETS:
            r = subprocess.run(cmd + [target], env=env, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, f"make {target}: {r.stdout}{r.stderr}")
            out += r.stdout
        lines = []
        if os.path.exists(log):
            with open(log) as f:
                lines = f.read().splitlines()
        return lines, out

    def test_unset_runs_every_package_as_today(self):
        lines, _ = self.run_make()
        self.assertEqual(lines, TODAY)

    def test_everything_pattern_runs_every_package_as_today(self):
        lines, _ = self.run_make("GO_TEST_PKGS=./...")
        self.assertEqual(lines, TODAY)

    def test_two_packages_in_two_modules_run_only_those(self):
        lines, out = self.run_make("GO_TEST_PKGS=./sdk/go/cmd/tfwctl ./xkms/avr")
        self.assertEqual(lines, [
            "sdk/go: go test -count=1 -tags tfwsim ./cmd/tfwctl",
            "sdk/go: go test -count=1 -coverprofile=../../coverage/sdk.out ./cmd/tfwctl",
            "xkms: go test -count=1 -tags codec_json,tfwsim example.test/xkms/avr",
            "xkms: go test -count=1 -tags codec_json -coverprofile=../coverage/xkms.out example.test/xkms/avr",
            f"sdk/go: golangci-lint run --config {CFG} ./cmd/tfwctl",
            f"sdk/go: golangci-lint run --config {CFG} --build-tags tfwsim ./cmd/tfwctl",
            f"xkms: golangci-lint run --config {CFG} --build-tags codec_json ./avr",
        ])
        self.assertIn("test/integration/esp32: no package selected by GO_LINT_PKGS/GO_TEST_PKGS, no golangci-lint", out)

    def test_module_without_a_selected_package_runs_nothing(self):
        lines, out = self.run_make("GO_TEST_PKGS=./test/integration/esp32")
        self.assertEqual(lines, [f"test/integration/esp32: golangci-lint run --config {CFG} ."])
        self.assertIn("sdk/go: no package selected by GO_TEST_PKGS, no go test", out)
        self.assertIn("xkms: no package selected by GO_TEST_PKGS, no coverage run", out)

    def test_xkms_e2e_alone_runs_no_unit_test(self):
        lines, out = self.run_make("GO_TEST_PKGS=./xkms/e2e")
        self.assertEqual(lines, [f"xkms: golangci-lint run --config {CFG} --build-tags codec_json ./e2e"])
        self.assertIn("xkms: GO_TEST_PKGS selects only its e2e package, no go test", out)

    def test_lint_pkgs_override_test_pkgs_for_lint(self):
        lines, _ = self.run_make("GO_TEST_PKGS=./sdk/go/cmd/tfwctl", "GO_LINT_PKGS=./sdk/go/sim/... ./xkms/avr/")
        self.assertEqual(lines, [
            "sdk/go: go test -count=1 -tags tfwsim ./cmd/tfwctl",
            "sdk/go: go test -count=1 -coverprofile=../../coverage/sdk.out ./cmd/tfwctl",
            f"sdk/go: golangci-lint run --config {CFG} ./sim/...",
            f"sdk/go: golangci-lint run --config {CFG} --build-tags tfwsim ./sim/...",
            f"xkms: golangci-lint run --config {CFG} --build-tags codec_json ./avr",
        ])


if __name__ == "__main__":
    unittest.main()
