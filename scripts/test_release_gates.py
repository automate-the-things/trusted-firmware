# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for .github/workflows/release-gates.yml, the gates of a release (make scripts-test).

A release runs the jobs of ci.yml, and nightly.yml's fips and scans.yml's scans
and trivy, copied without their conditions. These tests hold the copy to its
sources: every job, every matrix leg, every make target and check script, the
action pins and the time limits. A job that could be skipped, or that reads
another commit than the one released, fails them too. Each rule is also shown
to fail on a changed copy of the text.
"""

import fnmatch
import os
import re
import subprocess
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
WORKFLOWS = os.path.join(ROOT, ".github", "workflows")

# Each job of release-gates.yml, and the workflow whose job of that name it copies.
GATES = {
    "toolchain": "ci.yml",
    "image": "ci.yml",
    "unit": "ci.yml",
    "lint": "ci.yml",
    "lint-gates": "ci.yml",
    "cortex-m": "ci.yml",
    "tfm-secure": "ci.yml",
    "esp32-build": "ci.yml",
    "esp32-qemu-test": "ci.yml",
    "optee-stack": "ci.yml",
    "optee": "ci.yml",
    "integration-image": "ci.yml",
    "integration": "ci.yml",
    "template-harness": "ci.yml",
    "signatures": "ci.yml",
    "gitleaks": "ci.yml",
    "fips": "nightly.yml",
    "scans": "scans.yml",
    "trivy": "scans.yml",
}

# What a source job runs and its gate does not: {command: (the gate that runs it, the reason)}.
OMITTED = {
    "make docker-build-toolchain": ("toolchain", "the image is built once and handed on"),
    "make docker-build-it": ("integration-image", "the image is built once and handed on"),
    "make docker-images": (None, "scans takes the two images toolchain and integration-image built"),
    "make docker-image-esp32": ("esp32-build", "ci.yml's image job builds it only to check its history"),
    "make esp32-image": ("esp32-build", "ci.yml's image job builds it only to check its history"),
    "make optee-stack-key": ("optee-stack", "the stack is handed on, not looked up by its key"),
    "make releasability": (None, "for a documents-only pull request; make security-novuln runs it in lint"),
    "scripts/ci-affected.py": (None, "a release checks every package, not the affected ones"),
    "scripts/ci-registry-login.sh": (None, "a self-hosted runner's registry"),
    "scripts/reap-stale-ci-stacks.sh": (None, "a self-hosted runner's leftovers"),
    "scripts/trim-ci-caches.sh": (None, "a self-hosted runner's caches"),
    "scripts/trim-ci-images.sh": (None, "a self-hosted runner's images"),
    "scripts/install-trivy.sh": (None, "for the misconfiguration scan, which is advisory"),
    "uses actions/cache": (None, "a gate saves no cache"),
    "uses actions/cache/save": (None, "a gate saves no cache"),
    "uses actions/cache/restore": (None, "a Go cache holds another commit's test and lint results"),
    "uses github/codeql-action/upload-sarif": (None, "a report, not a check"),
}

# The parts a step's `if` may have: none skips a check by event, path, label,
# draft or repository variable.
STEP_CONDITIONS = (
    r"always\(\)",
    r"!cancelled\(\)",
    r"failure\(\)",
    r"env\.[A-Z0-9_]+_IMAGE != ''",
    r"env\.TEMPLATE_HARNESS_TEST != 'none'",
    r"matrix\.leg == '[a-z0-9-]+'",
    r"steps\.scans\.outputs\.fired != ''",
)

TOOLS = re.compile(
    r"\bgo (?:build|vet|test -race|mod verify)|\bgofmt -l|\bgolangci-lint run|\bgosec -quiet|\bmod verify"
    r"|\btrivy image|\bverify-commit|gitleaks\" git|\bsha256sum -c|\bgo tool cover")
MAKE_VARS = re.compile(r"(?:BOARD|CRYPTO|PROVISION|OPTEE_XTEST_LEG|BOOT_[A-Z]+|ESP_[A-Z_]+)=\S+")


def read(name):
    with open(os.path.join(WORKFLOWS, name), encoding="utf-8") as f:
        return f.read()


def uncommented(text):
    lines = (l for l in text.splitlines() if not l.lstrip().startswith("#"))
    return "\n".join(re.sub(r"\s+# .*$", "", l) for l in lines) + "\n"


def jobs(text):
    """{job: its text}, without the comments."""
    _, _, body = uncommented(text).partition("\njobs:\n")
    parts = re.split(r"(?m)^  ([a-z0-9_-]+):\n", body)
    return dict(zip(parts[1::2], parts[2::2]))


def head(job):
    return job.partition("    steps:\n")[0]


def steps(job):
    return re.split(r"(?m)^      - ", job.partition("    steps:\n")[2])[1:]


def legs(job):
    """The matrix legs, each as a sorted tuple of `key=value`; one empty leg without a matrix."""
    _, _, matrix = head(job).partition("      matrix:\n")
    matrix = re.match(r"(?: {8}.*\n)*", matrix).group(0)
    out = [()]
    for key, values in re.findall(r"(?m)^        ([a-z]+): \[([^]]*)\]$", matrix):
        out = [leg + ("%s=%s" % (key, v.strip()),) for leg in out for v in values.split(",")]
    include = matrix.partition("        include:\n")[2]
    if include:
        out = [tuple("%s=%s" % kv for kv in re.findall(r"([a-z]+): (.+)", entry))
               for entry in re.split(r"(?m)^          - ", include)[1:]]
    return {tuple(sorted(leg)) for leg in out}


def commands(job):
    """What the job's steps run: scripts, tools, and make targets with their board switches."""
    text = "\n".join(re.sub(r"\Aname: .*\n", "", s) for s in steps(job))
    text = re.sub(r"\$\{\{ *(.*?) *\}\}", lambda m: "<%s>" % m.group(1).replace(" ", ""), text)
    text = re.sub(r"\n +(?=[A-Z_]+=)", " ", text)
    text = re.sub(r"echo \"::error.*", "", text)
    found = set(re.findall(r"\bscripts/[\w./-]+\.(?:sh|py)\b", text)) | set(TOOLS.findall(text))
    found |= {"uses " + u for u in re.findall(r"uses: ([\w./-]+)@", text)}
    text = re.sub(r"--eval '[^']*'", "", text)
    for call in re.findall(r"(?:^|[\s\"'(])make ([^\n;&|\"')]*)", text):
        words = call.split()
        switches = [w for w in words if MAKE_VARS.fullmatch(w)]
        skipped = ["-o " + b for a, b in zip(words, words[1:]) if a == "-o"]
        targets = [w for i, w in enumerate(words)
                   if re.fullmatch(r"[a-z][\w.<>-]*|\$OPTEE_TARGETS", w) and (i == 0 or words[i - 1] != "-o")]
        found |= {" ".join(["make", t] + switches + skipped) for t in targets}
    return found


def errors(gates_text, sources):
    """Every way release-gates.yml is not its sources run whole on the released commit."""
    out = []
    text, gates = uncommented(gates_text), jobs(gates_text)
    for word in ("needs.preflight", "github.sha", "github.event", "github.ref", "secrets: inherit"):
        if word in text:
            out.append("reads %s: a release runs on inputs.sha, whole" % word)
    declared = re.findall(r"(?m)^      ([A-Z_]+):\n", text.partition("\n    secrets:\n")[2].partition("\n    outputs:\n")[0])
    for name in sorted(set(re.findall(r"secrets\.([A-Za-z_]+)", text)) - set(declared)):
        out.append("reads the secret %s, which it does not declare" % name)
    for name in sorted(set(gates) - set(GATES)):
        out.append("the job %s has no source in GATES" % name)
    for name, source in GATES.items():
        if name not in sources[source]:
            out.append("%s has no job %s to hold the gate to" % (source, name))
            continue
        if name not in gates:
            out.append("the gate %s is missing" % name)
            continue
        out += ["%s: %s" % (name, e) for e in job_errors(gates[name], sources[source][name])]
    return out


def job_errors(gate, source):
    out = []
    if re.search(r"(?m)^    if:", gate):
        out.append("the job has an `if`: a skipped job counts as passed")
    if "continue-on-error" in gate:
        out.append("continue-on-error lets it fail unseen")
    for leg in sorted(legs(source) - legs(gate)):
        out.append("the leg %s is missing" % " ".join(leg))
    if "matrix:" in gate and "fail-fast: false" not in gate:
        out.append("fail-fast must be false")
    named = set(re.findall(r"matrix\.leg == '([^']+)'", gate))
    for leg in sorted(legs(gate)) if named else ():
        if leg[0].partition("=")[2] not in named:
            out.append("no step runs the leg %s" % leg[0])
    checkouts = [s for s in steps(gate) if "actions/checkout@" in s]
    if not checkouts:
        out.append("no checkout")
    for s in checkouts:
        if "\n          ref: ${{ inputs.sha }}\n" not in s or "persist-credentials: false" not in s:
            out.append("a checkout is not at inputs.sha, without credentials")
    for cond in re.findall(r"(?m)^        if: (.*)$", gate):
        for part in re.sub(r"^\$\{\{ (.*) \}\}$", r"\1", cond).split(" && "):
            if not any(re.fullmatch(p, part) for p in STEP_CONDITIONS):
                out.append("a step's `if` has %r, which may skip a check" % part)
    for block in re.findall(r"(?m)^        run: (.*(?:\n(?: {10}.*)?)*)", gate):
        if "${{ inputs." in block:
            out.append("an input is expanded in a script: pass it by env")
    for command in sorted(commands(source) - commands(gate) - set(OMITTED)):
        out.append("does not run %r, which its source runs" % command)
    pins = dict(re.findall(r"uses: ([\w./-]+)@([0-9a-f]{40})", source))
    for action, pin in re.findall(r"uses: ([\w./-]+)@(\S+)", gate):
        if not re.fullmatch(r"[0-9a-f]{40}", pin) or pins.get(action, pin) != pin:
            out.append("%s is not at its source's pin" % action)
    limit = re.search(r"(?m)^    timeout-minutes: (\d+)$", gate)
    allowed = re.search(r"(?m)^    timeout-minutes: (.*)$", source)
    if not limit or not allowed or limit.group(1) not in re.findall(r"\d+", allowed.group(1)):
        out.append("the time limit is not its source's")
    return out


class ReleaseGates(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = read("release-gates.yml")
        cls.sources = {name: jobs(read(name)) for name in sorted(set(GATES.values()))}

    def changed(self, old, new, within=None):
        """The errors of the text with `old` made `new`, in one job when `within` names it."""
        start = self.text.index("\n  %s:\n" % within) if within else 0
        at = self.text.index(old, start)
        return errors(self.text[:at] + new + self.text[at + len(old):], self.sources)

    def assertCaught(self, found, message):
        self.assertTrue(any(message in e for e in found), "%r not in %r" % (message, found))

    def test_the_gates_are_their_sources(self):
        self.assertEqual(errors(self.text, self.sources), [])

    def test_every_omission_is_needed_and_its_gate_runs_it(self):
        gates = jobs(self.text)
        left = set().union(*(commands(self.sources[f][j]) - commands(gates[j]) for j, f in GATES.items()))
        self.assertEqual(set(OMITTED) - left, set())
        for command, (gate, _) in OMITTED.items():
            if gate:
                self.assertIn(command, commands(gates[gate]))

    def test_every_make_target_of_a_gate_is_defined(self):
        read_only = subprocess.run(["make", "-C", ROOT, "-pn", "help"], stdin=subprocess.DEVNULL, capture_output=True,
                                   text=True, timeout=300, check=True)
        rules = re.sub(r"(?m)^# Not a target:\n.*\n", "", read_only.stdout)
        defined = set(re.findall(r"(?m)^([\w.%-]+):(?!=)", rules))
        for name, job in jobs(self.text).items():
            here = defined | set(re.findall(r"--eval '([\w-]+):", job))
            called = {word for c in commands(job) if c.startswith("make ") for word in [c.split()[1]]}
            called |= {t for leg in legs(job) for v in leg if v.startswith("targets=") for t in v[8:].split()}
            for target in sorted(called - {"$OPTEE_TARGETS"}):
                for leg in legs(job):
                    whole = re.sub(r"<matrix\.([a-z]+)>", lambda m, leg=leg: dict(v.split("=", 1) for v in leg)[m.group(1)], target)
                    with self.subTest(gate=name, target=whole):
                        if name == "lint-gates" and whole not in here:
                            self.assertIn("if ! grep -qE '^lint-gates", job)  # the gate looks for it first, as ci.yml does
                            continue
                        self.assertTrue(any(fnmatch.fnmatchcase(whole, d.replace("%", "*")) for d in here), whole)

    def test_fips_uses_the_go_of_the_nightly_run(self):
        nightly = re.search(r"(?m)^  GO_VERSION: '?([0-9.]+)", read("nightly.yml")).group(1)
        self.assertIn("go-version: '%s'" % nightly, jobs(self.text)["fips"])

    def test_the_caller_passes_what_the_gates_declare(self):
        call = jobs(read("release-on-push.yml"))["gates"]
        declared = re.findall(r"(?m)^      ([A-Z_]+):\n", self.text.partition("\n    secrets:\n")[2].partition("\n    outputs:\n")[0])
        self.assertEqual(re.findall(r"(?m)^      ([A-Z_]+): \$\{\{ secrets\.\1 \}\}$", call), declared)
        self.assertNotIn("inherit", call)

    def test_a_missing_gate_is_caught(self):
        for name in GATES:
            with self.subTest(name):
                self.assertCaught(self.changed("\n  %s:\n" % name, "\n  renamed:\n"), "the gate %s is missing" % name)

    def test_a_missing_leg_is_caught(self):
        self.assertCaught(self.changed(", race]", "]", "unit"), "unit: the leg leg=race is missing")
        self.assertCaught(self.changed("2, 3, 4, 5]", "2, 3, 4]", "integration"), "the leg shard=5 is missing")
        self.assertCaught(self.changed("- leg: pkcs11", "- leg: other", "optee"), "the leg leg=pkcs11")
        self.assertCaught(self.changed("part: prov\n", "part: gate\n", "esp32-qemu-test"), "the leg part=prov target=esp32c3")

    def test_a_leg_no_step_runs_is_caught(self):
        self.assertCaught(self.changed("matrix.leg == 'race'", "matrix.leg == 'shard-1'", "unit"), "no step runs the leg leg=race")

    def test_a_job_that_can_be_skipped_is_caught(self):
        limit = "    timeout-minutes: 45\n"
        self.assertCaught(self.changed(limit, "    if: ${{ inputs.version != '' }}\n" + limit), "lint-gates: the job has an `if`")
        self.assertCaught(self.changed(limit, "    continue-on-error: true\n" + limit), "lint-gates: continue-on-error")
        self.assertCaught(self.changed("if: ${{ !cancelled() }}", "if: ${{ !cancelled() && vars.GATE != 'off' }}", "image"),
                          "vars.GATE")

    def test_another_commit_is_caught(self):
        ref = "          ref: ${{ inputs.sha }}\n"
        for name in GATES:
            with self.subTest(name):
                self.assertCaught(self.changed(ref, "", name), "%s: a checkout is not at inputs.sha" % name)
        for word in ("needs.preflight.outputs.docs_only", "github.sha", "github.event_name", "github.ref"):
            with self.subTest(word):
                self.assertCaught(self.changed(ref, "          ref: ${{ %s }}\n" % word), "reads %s" % word[:12].rstrip("_"))

    def test_an_undeclared_secret_is_caught(self):
        self.assertCaught(self.changed("${{ github.token }}", "${{ secrets.OTHER_TOKEN }}"), "the secret OTHER_TOKEN")

    def test_an_input_in_a_script_is_caught(self):
        self.assertCaught(self.changed("        run: |\n", "        run: |\n          echo ${{ inputs.version }}\n", "signatures"),
                          "signatures: an input is expanded in a script")

    def test_a_check_that_is_not_run_is_caught(self):
        for name, old, new, command in (
                ("image", '"make lint ', '"make help ', "make lint"),
                ("image", '"make build ', '"make help ', "make build"),
                ("image", "assert-build-tags.sh", "other.sh", "scripts/assert-build-tags.sh"),
                ("unit", '"make test-shard-4 ', '"make test-shard-3 ', "make test-shard-4"),
                ("lint", '"make vuln ', '"make help ', "make vuln"),
                ("lint", "-o lint ", "-o lint -o releasability ", "make security-novuln -o lint"),
                ("lint-gates", '"make lint-gates ', '"make lint ', "make lint-gates"),
                ("cortex-m", '" make firmware BOARD=nrf54l15-dk', '" make firmware BOARD=mps2-an505', "make firmware BOARD=nrf54l15-dk"),
                ("tfm-secure", "scripts/tfm-qemu-smoke.sh", "true", "scripts/tfm-qemu-smoke.sh"),
                ("optee", "make $OPTEE_TARGETS", "make help", "make $OPTEE_TARGETS"),
                ("scans", "make deps-check", "make help", "make deps-check"),
                ("scans", "trivy image --input", "trivy help", "trivy image"),
                ("trivy", "aquasecurity/trivy-action", "actions/setup-go", "uses aquasecurity/trivy-action")):
            with self.subTest(command):
                self.assertCaught(self.changed(old, new, name), "%s: does not run '%s" % (name, command))

    def test_another_pin_or_time_limit_is_caught(self):
        self.assertCaught(self.changed("trivy-action@ed142fd0673e97e23eac54620cfb913e5ce36c25", "trivy-action@v0.36.0"),
                          "trivy: aquasecurity/trivy-action is not at its source's pin")
        self.assertCaught(self.changed("timeout-minutes: 180", "timeout-minutes: 7"), "optee-stack: the time limit")


if __name__ == "__main__":
    unittest.main()
