# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""`go mod verify` runs nightly, never on a pull request (make scripts-test).

`go mod verify` reads the module cache and the network. ci.yml's Lint job runs
`make -o ... security-novuln` on every pull request; scans.yml runs
`make go-mod-verify` nightly. These cases read make's own rule database
(`make -qp`, nothing runs) and prove:

  - no recipe the pull request's security-novuln reaches, after the targets
    ci.yml's Lint step skips with -o, runs `go mod verify`;
  - go-mod-verify verifies every module in GO_MODULES, sdk/go included, so
    the move off the pull request drops nothing;
  - scans.yml (the nightly) runs `make go-mod-verify`.
"""
import os
import re
import subprocess
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CI = os.path.join(REPO, ".github", "workflows", "ci.yml")
SCANS = os.path.join(REPO, ".github", "workflows", "scans.yml")
PRINT = "tfw-print-%: ; @echo $($*)"


def make(*args):
    return subprocess.run(["make", "--no-print-directory", *args], cwd=REPO,
                          capture_output=True, text=True, timeout=120)


def database():
    """target -> (prerequisites, recipe text) from `make -qp`."""
    out = make("-qp").stdout
    rules = {}
    cur = None
    for line in out.splitlines():
        if line.startswith("\t"):
            if cur is not None:
                for t in cur:
                    rules[t][1].append(line[1:])
            continue
        if line.startswith("#"):
            continue  # make's notes between a rule and its recipe
        cur = None
        if not line:
            continue
        m = re.match(r"^([^\s:=#][^:=]*?):(?![=:])\s*(.*)$", line)
        if m is None:
            continue
        targets = m.group(1).split()
        prereqs = [p for p in m.group(2).split() if p != "|"]
        cur = targets
        for t in targets:
            rules.setdefault(t, ([], []))[0].extend(prereqs)
    return rules


def pr_skips():
    """The targets ci.yml's Lint step skips (-o) in its security-novuln run."""
    with open(CI) as fh:
        text = fh.read()
    runs = [l for l in text.splitlines() if "run:" in l and re.search(r"\bsecurity-novuln\b", l)]
    if len(runs) != 1:
        raise AssertionError(f"one `make ... security-novuln` run line expected in ci.yml: {runs}")
    return set(re.findall(r"-o ([A-Za-z0-9_-]+)", runs[0]))


class GoModVerifyNightly(unittest.TestCase):
    def test_pull_request_security_novuln_runs_no_go_mod_verify(self):
        rules = database()
        skip = pr_skips()
        self.assertIn("go-mod-verify", skip)
        self.assertIn("security-novuln", rules)
        seen, todo, found = set(), ["security-novuln"], []
        while todo:
            t = todo.pop()
            if t in seen or t in skip:
                continue
            seen.add(t)
            prereqs, recipe = rules.get(t, ([], []))
            if any("mod verify" in r for r in recipe):
                found.append(t)
            todo.extend(prereqs)
        self.assertIn("sdk-verify", seen, "sdk-verify still runs on a pull request")
        self.assertEqual(found, [], "a pull request target runs `go mod verify`")

    def test_go_mod_verify_covers_every_module(self):
        mods = make("--eval", PRINT, "tfw-print-GO_MODULES").stdout.split()
        sdk = make("--eval", PRINT, "tfw-print-SDK_DIR").stdout.strip()
        self.assertIn(sdk, mods)
        r = make("-n", "go-mod-verify", "GO=go")
        self.assertEqual(r.returncode, 0, r.stderr)
        loop = re.search(r"for d in ([^;]*);", r.stdout)
        self.assertIsNotNone(loop, r.stdout)
        self.assertEqual(loop.group(1).split(), mods)
        self.assertIn("go mod verify", r.stdout)

    def test_nightly_runs_go_mod_verify(self):
        with open(SCANS) as fh:
            self.assertRegex(fh.read(), r"make go-mod-verify\b")


if __name__ == "__main__":
    unittest.main()
