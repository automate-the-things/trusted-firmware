#!/usr/bin/env python3
"""The ESP32 QEMU dispatch workflow's drift guard: the workflow repeats a
job of ci.yml, and the two must not part.

.github/workflows/esp32-qemu-dispatch.yml runs ci.yml's esp32-qemu-test on
any branch by workflow_dispatch, in its own workflow so ci.yml's literal
`CI Gate` job stays as the CI template has it. These tests hold it there:

  D1  its triggers are workflow_dispatch and a pull_request limited to the
      file itself, and nothing else;
  D2  no job is named `CI Gate`, and no job or workflow name is an
      expression (an expression could render as `CI Gate`);
  D3  its test job's steps equal ci.yml's esp32-qemu-test steps, `if:` keys
      aside, so a change to one fails here until the other follows. Its two
      other jobs resolve and build the image that job runs on.

Standard library only; the workflow text is read with test_ci_workflow_text.load.

Run: python3 scripts/test_esp32_qemu_dispatch.py
"""

import os
import unittest

from test_ci_workflow_text import load

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
SELF = ".github/workflows/esp32-qemu-dispatch.yml"
DISPATCH = os.path.join(REPO, SELF)
CI = os.path.join(REPO, ".github", "workflows", "ci.yml")


def steps_without_if(job):
    return [{k: v for k, v in step.items() if k != "if"} for step in job.get("steps") or []]


# #1535: ci.yml's esp32-qemu-test is a matrix of legs, one machine and one
# part each, whose union is `make esp32-qemu-test`; the dispatch runs that
# whole target in one job. These are the leg's words for it.
LEG = "-test-${{ matrix.target }} ESP_QEMU_PART=${{ matrix.part }}"
LEG_BUILD_ID = "-${{ matrix.target }}-${{ matrix.part }}"


def as_one_run(value):
    """ci.yml's leg text as the whole run's: the matrix's target and part dropped."""
    if isinstance(value, dict):
        return {k: as_one_run(v) for k, v in value.items()}
    if isinstance(value, list):
        return [as_one_run(v) for v in value]
    if isinstance(value, str):
        return value.replace(LEG, "-test").replace(LEG_BUILD_ID, "")
    return value


class Esp32QemuDispatchTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.wf = load(DISPATCH)
        cls.ci = load(CI)

    def test_d1_triggers(self):
        on = self.wf["on"]
        self.assertIsInstance(on, dict)
        self.assertEqual(sorted(on), ["pull_request", "workflow_dispatch"])
        self.assertFalse(on["workflow_dispatch"], "workflow_dispatch takes no inputs")
        pr = on["pull_request"]
        self.assertIsInstance(pr, dict)
        self.assertEqual(sorted(pr), ["paths"])
        self.assertEqual(pr["paths"], [SELF])

    def test_d2_no_ci_gate_name(self):
        self.assertEqual(self.wf["name"], "ESP32 QEMU dispatch")
        jobs = self.wf["jobs"]
        self.assertEqual(sorted(jobs), ["esp32-image", "esp32-qemu-dispatch", "preflight"])
        for jid, job in jobs.items():
            name = job.get("name", jid)
            self.assertNotIn("${{", name, f"job {jid}: name is an expression")
            self.assertNotEqual(name.strip().lower(), "ci gate", f"job {jid} is named CI Gate")
        self.assertEqual(jobs["esp32-qemu-dispatch"]["name"], "ESP32 QEMU dispatch")

    def test_d2_concurrency(self):
        c = self.wf["concurrency"]
        self.assertEqual(c["group"], "esp32-qemu-dispatch-${{ github.ref }}")
        self.assertEqual(c["cancel-in-progress"], "true")

    def test_d3_steps_follow_ci(self):
        ours = steps_without_if(self.wf["jobs"]["esp32-qemu-dispatch"])
        theirs = as_one_run(steps_without_if(self.ci["jobs"]["esp32-qemu-test"]))
        self.assertTrue(theirs, "ci.yml has no esp32-qemu-test steps")
        self.assertEqual(ours, theirs, "esp32-qemu-dispatch.yml's steps differ from ci.yml's esp32-qemu-test")

    def test_d3_env_and_timeout_follow_ci(self):
        ours, theirs = self.wf["jobs"]["esp32-qemu-dispatch"], self.ci["jobs"]["esp32-qemu-test"]
        self.assertEqual(ours.get("env"), as_one_run(theirs.get("env")))
        self.assertEqual(ours.get("timeout-minutes"), theirs.get("timeout-minutes"))


if __name__ == "__main__":
    unittest.main()
