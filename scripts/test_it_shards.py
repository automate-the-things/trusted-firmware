# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for the Integration shards, make integration-test-shard-N (make scripts-test).

#1622: CI runs the integration stage as one Integration leg per shard
(.github/workflows/ci.yml), each `make integration-test-shard-N`, and the shard
lists live once, in mk/stages.mk. These tests hold the lists to IT_GATES, the
gates of `make integration-test-host`, with integration-test-boot as its parts
(mk/boot.mk BOOT_INT_PARTS): every gate in exactly one shard, none other, and
every shard a leg of the workflow's matrix, so the shards together are
`make integration-test`.
"""

import os
import re
import subprocess
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
WORKFLOW = os.path.join(REPO, ".github", "workflows", "ci.yml")
# GitHub stops reading a workflow at about 512,000 bytes (a run of 0 jobs).
WORKFLOW_CAP = 511000


def make(*args):
    """Run make in the repository, quietly; return (rc, stdout + stderr)."""
    p = subprocess.run(
        ["make", "-s", "--no-print-directory", *args],
        cwd=REPO, capture_output=True, text=True, check=False)
    return p.returncode, p.stdout + p.stderr


def shard_lists(*overrides):
    """make it-shards-list: (IT_GATES with integration-test-boot as its parts, {N: [gates]})."""
    rc, out = make("it-shards-list", *overrides)
    if rc != 0:
        raise AssertionError(out)
    gates, parts, shards = None, [], {}
    for line in out.splitlines():
        name, _, value = line.partition(" ")
        if name == "IT_GATES":
            gates = value.split()
        elif name == "BOOT_INT_PARTS":
            parts = value.split()
        elif name.startswith("IT_SHARD_"):
            shards[int(name[len("IT_SHARD_"):])] = value.split()
    if gates is None:
        raise AssertionError("make it-shards-list printed no IT_GATES line:\n" + out)
    expanded = []
    for g in gates:
        if g == "integration-test-boot":
            expanded += ["integration-test-boot-%s" % p for p in parts]
        else:
            expanded.append(g)
    return expanded, shards


def shard_errors(gates, shards):
    """Each way the shards are not IT_GATES, as a sentence naming the fix."""
    errors, seen = [], {}
    for n in sorted(shards):
        for g in shards[n]:
            if g not in gates:
                errors.append("shard %d runs %s, which is not in IT_GATES; fix: delete it "
                              "from shard %d, or add it to IT_GATES" % (n, g, n))
            elif g in seen:
                errors.append("runs %s in shard %d and again in shard %d; fix: delete it "
                              "from shard %d" % (g, seen[g], n, n))
            else:
                seen[g] = n
    for g in gates:
        if g not in seen:
            errors.append("%s is in IT_GATES and in no shard, so CI never runs it; fix: "
                          "add it to one IT_SHARD_N in mk/stages.mk" % g)
    return errors


def read_workflow():
    with open(WORKFLOW, encoding="utf-8") as f:
        return f.read()


def integration_job(text):
    m = re.search(r"^  integration:\n(.*?)(?=^  [a-z])", text, re.MULTILINE | re.DOTALL)
    if not m:
        raise AssertionError("ci.yml has no integration job")
    return "\n".join(l for l in m.group(1).splitlines() if not l.lstrip().startswith("#"))


class ShardLists(unittest.TestCase):
    def test_every_gate_is_in_exactly_one_shard(self):
        gates, shards = shard_lists()
        self.assertTrue(shards, "mk/stages.mk defines no IT_SHARD_N")
        self.assertIn("integration-test-boot-1", gates, "integration-test-boot has no parts")
        self.assertEqual(shard_errors(gates, shards), [])

    def test_integration_test_host_runs_it_gates(self):
        _, db = make("-pq", "it-shards-list")
        deps = re.search(r"(?m)^integration-test-host: (.*)$", db)
        self.assertIsNotNone(deps, "make knows no integration-test-host")
        rc, gates = make("--eval", "it-gates:\n\t@echo $(IT_GATES)\n", "it-gates")
        self.assertEqual(rc, 0, gates)
        self.assertEqual(deps.group(1).split(), ["integration-test-tools"] + gates.split(),
                         "integration-test-host must run IT_GATES, in order")

    def test_integration_test_boot_runs_every_part_in_order(self):
        rc, out = make("-n", "integration-test-boot", "MAKE=echo")
        self.assertEqual(rc, 0, out)
        rc2, parts = make("--eval", "boot-parts:\n\t@echo $(BOOT_INT_PARTS)\n", "boot-parts")
        self.assertEqual(rc2, 0, parts)
        self.assertEqual(parts.split(), ["1", "2", "3", "4"])
        self.assertIn("for p in 1 2 3 4; do echo --no-print-directory integration-test-boot-$p "
                      "|| exit 1; done", out)

    def test_a_gate_in_two_shards_is_named_with_its_fix(self):
        gates, shards = shard_lists("IT_SHARD_2=integration-test-boot-2 sdk-test")
        self.assertIn("runs sdk-test in shard 2 and again in shard 4; fix: delete it "
                      "from shard 4", shard_errors(gates, shards))

    def test_a_gate_in_no_shard_is_named_with_its_fix(self):
        gates, shards = shard_lists("IT_SHARD_3=")
        self.assertIn("integration-test-boot-3 is in IT_GATES and in no shard, so CI never "
                      "runs it; fix: add it to one IT_SHARD_N in mk/stages.mk",
                      shard_errors(gates, shards))


class ShardTarget(unittest.TestCase):
    # -o integration-test-tools: the tool check is the stage's, not what these tests pin.
    def test_a_green_shard_prints_one_pass_per_gate(self):
        rc, out = make("-o", "integration-test-tools", "integration-test-host-shard-5", "MAKE=true")
        self.assertEqual(rc, 0, out)
        _, shards = shard_lists()
        for g in shards[5]:
            self.assertRegex(out, r"(?m)^integration-test-host-shard-5: PASS %s [0-9]+s$" % re.escape(g))
        self.assertNotIn("FAIL", out)

    def test_a_failing_gate_does_not_stop_the_shard(self):
        rc, out = make("-o", "integration-test-tools", "integration-test-host-shard-5", "MAKE=false")
        self.assertNotEqual(rc, 0, out)
        _, shards = shard_lists()
        self.assertGreater(len(shards[5]), 1, "pick a shard of more than one gate")
        for g in shards[5]:
            self.assertRegex(out, r"(?m)^integration-test-host-shard-5: FAIL %s [0-9]+s$" % re.escape(g))
        self.assertNotIn("green", out)

    def test_an_unknown_shard_is_refused(self):
        rc, out = make("-o", "integration-test-tools", "integration-test-host-shard-99", "MAKE=true")
        self.assertNotEqual(rc, 0, out)
        self.assertIn("integration-test-host-shard-99: no such shard", out)

    def test_the_shard_runs_its_host_shard_in_the_integration_image(self):
        rc, out = make("-n", "integration-test-shard-2", "MAKE=echo")
        self.assertEqual(rc, 0, out)
        self.assertIn("integration-test IT_CMD=make integration-test-host-shard-2", out)


class Workflow(unittest.TestCase):
    def test_the_workflow_is_under_the_size_cap(self):
        size = os.path.getsize(WORKFLOW)
        self.assertLess(size, WORKFLOW_CAP,
                        "ci.yml is %d bytes; GitHub reads no job past about 512,000" % size)

    def test_the_matrix_has_one_leg_per_shard_and_the_gate_requires_it(self):
        _, shards = shard_lists()
        text = read_workflow()
        job = integration_job(text)
        m = re.search(r"(?m)^        shard: \[([^]]*)\]$", job)
        self.assertIsNotNone(m, "the integration job has no strategy.matrix.shard")
        self.assertEqual(sorted(int(x) for x in m.group(1).split(",")), sorted(shards),
                         "the matrix must have one leg per IT_SHARD_N in mk/stages.mk")
        self.assertRegex(job, r"(?m)^      fail-fast: false$",
                         "fail-fast cancels the other legs on the first red one")
        self.assertRegex(job, r"(?m)^    name: Integration \[integration image")
        runs = re.findall(r"(?m)^ +make (integration-test\S*(?: matrix\.shard \}\})?) ", job)
        self.assertEqual(runs, ["integration-test-shard-${{ matrix.shard }}"],
                         "each leg runs make integration-test-shard-N, once")
        self.assertIn("${{ matrix.shard }}", re.search(r"(?m)^      IT_PROJECT: .*$", job).group(0),
                      "each leg needs its own compose project")
        # ci-template v1.86.3: a failed artifact download is retried once, then
        # the job pulls the image from the registry; the pull step fails the job.
        steps = re.split(r"(?m)^(?=      - )", job)
        lenient = [s for s in steps if "continue-on-error" in s]
        self.assertEqual(len(lenient), 2, "only the image download and its retry may go on after an error")
        for s in lenient:
            self.assertRegex(s, r"(?m)^        uses: actions/download-artifact@")
        needs = re.search(r"^  ci-gate:\n.*?^    needs: \[([^]]*)\]", text, re.MULTILINE | re.DOTALL)
        self.assertIn("integration", [n.strip() for n in needs.group(1).split(",")])
        self.assertRegex(text, r'(?m)^ +check integration +"\$\{\{ needs\.integration\.result \}\}"')

    def test_the_workflow_parses(self):
        try:
            import yaml
        except ImportError:
            self.skipTest("PyYAML is not installed")
        with open(WORKFLOW, encoding="utf-8") as f:
            doc = yaml.safe_load(f)
        self.assertEqual(doc["jobs"]["integration"]["strategy"]["matrix"]["shard"], [1, 2, 3, 4, 5])


if __name__ == "__main__":
    unittest.main()
