# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""integration-test-boot-enrol (mk/boot.mk, #55) stays on the in-process
ACME server and reaps its listener when the harness fails (make scripts-test).

The recipe runs with MAKE pointed at a stub, so no firmware, simulator or Go
test runs: the stub records each sub-make's arguments, fails the harness at
once and keeps the hw-enroll listener (and a child of it) waiting, as a
listener in CONNECT_WAIT does."""

import os
import select
import subprocess
import sys
import tempfile
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)

SCRUB = ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "MAKEOVERRIDES", "BOARD", "CRYPTO", "ETH", "DEVICE", "RELEASE")

STUB = """#!%s
import json, os, socket, subprocess, sys, time
out = os.environ["STUB_OUT"]
args = sys.argv[1:]
if "hw-enroll" in args:
    with open(os.path.join(out, "enrol.json"), "w") as f:
        json.dump({"args": args}, f)
    if os.environ.get("STUB_PUBLISH") != "1":
        sys.exit(4)  # a listener that fails before it binds: nothing published
    gate = os.environ.get("STUB_GATE")
    if gate:  # a slow go test build: held until the test opens the gate
        with open(gate + ".reached", "w") as f:  # FIFO: tells the test it is held
            f.write("1")
        with open(gate) as f:  # FIFO: blocks until the test releases it
            f.read()
    device = [a[len("DEVICE="):] for a in args if a.startswith("DEVICE=")][-1]
    host, port = device.rsplit(":", 1)
    ln = socket.socket()
    ln.bind((host, int(port)))  # port 0: the kernel picks, as net.Listen does
    ln.listen(1)
    bound = ln.getsockname()[1]
    # go test -v streams the run's t.Log line (xkms/e2e listeningLine) to the recipe's log.
    print("    hw_enroll_test.go:1: hw-enroll listening on port %%d" %% bound, flush=True)
    child = subprocess.Popen(["sleep", "300"])
    with open(os.path.join(out, "enrol.json"), "w") as f:
        json.dump({"args": args, "child": child.pid, "bound": bound}, f)
    with open(os.path.join(out, "started"), "w") as f:  # the FIFO: wakes the harness stub
        f.write("1")
    child.wait()
    sys.exit(0)
if "boot-harness-run" in args:
    with open(os.path.join(out, "peer"), "w") as f:
        f.write(os.environ.get("TFW_SIMAVR_NET_PEER", ""))
    with open(os.path.join(out, "started")) as f:  # blocks until the listener stub is up
        f.read()
    sys.exit(3)
sys.exit(0)
"""


def exits_within(pid, seconds):
    """1 when pid has exited (a zombie counts) within seconds: a pidfd turns
    readable at the exit, so this waits on the event, not the clock."""
    try:
        fd = os.pidfd_open(pid)
    except ProcessLookupError:
        return True
    try:
        return bool(select.select([fd], [], [], seconds)[0])
    finally:
        os.close(fd)


def within(seconds, fn):
    """Runs fn (a blocking FIFO open) and waits for it to return, failing
    after seconds: the wait is on fn's event, the bound only catches a hang."""
    done = threading.Event()
    threading.Thread(target=lambda: (fn(), done.set()), daemon=True).start()
    return done.wait(seconds)


def recipe(tmp, publish, build=None, gate=None):
    """The integration-test-boot-enrol command with MAKE pointed at the stub,
    in a bench environment that names an external ACME server and a device."""
    stub = os.path.join(tmp, "make-stub")
    with open(stub, "w") as f:
        f.write(STUB % sys.executable)
    os.chmod(stub, 0o755)
    env = {k: v for k, v in os.environ.items() if k not in SCRUB}
    os.mkfifo(os.path.join(tmp, "started"))
    env.update(STUB_OUT=tmp, STUB_PUBLISH="1" if publish else "0",
               ACME_DIRECTORY="https://acme.example.invalid/directory",
               ACME_ROOTS="/nonexistent/roots.pem", DEVICEID="04" + "11" * 64)
    env.pop("STUB_GATE", None)
    if gate:
        os.mkfifo(gate)
        os.mkfifo(gate + ".reached")
        env["STUB_GATE"] = gate
    # BOOT_ENROL_PORT is no setting: a caller's value must
    # not reach either side.
    args = ["make", "--no-print-directory", "integration-test-boot-enrol",
            "MAKE=" + stub, "BUILD_DIR=" + (build or os.path.join(tmp, "build")),
            "BOOT_ENROL_PORT=1"]
    return args, env


def run_recipe(tmp, publish, timeout):
    args, env = recipe(tmp, publish)
    return subprocess.run(args, cwd=REPO, env=env, capture_output=True, text=True, timeout=timeout)


class TestBootEnrolTarget(unittest.TestCase):
    def test_external_acme_never_reached_and_listener_reaped(self):
        import json
        with tempfile.TemporaryDirectory() as tmp:
            began = time.monotonic()
            try:
                run = run_recipe(tmp, publish=True, timeout=60)
            except subprocess.TimeoutExpired:
                self.fail("the recipe waited on the listener after the harness failed")
            took = time.monotonic() - began
            self.assertNotEqual(0, run.returncode, run.stdout + run.stderr)
            self.assertIn("harness rc=3", run.stdout)
            self.assertLess(took, 30, "the listener was not killed on harness failure")
            with open(os.path.join(tmp, "enrol.json")) as f:
                enrol = json.load(f)
            args = enrol["args"]
            for empty in ("ACME_DIRECTORY=", "ACME_ROOTS=", "DEVICEID="):
                self.assertIn(empty, args)
            # The listener binds port 0 itself: no port is
            # picked, released and handed over before it listens.
            self.assertEqual(["DEVICE=127.0.0.1:0"], [a for a in args if a.startswith("DEVICE=")])
            # The port comes back through hw-enroll's own output (#1607): it
            # is given no file to write.
            self.assertEqual([], [a for a in args if a.startswith("LISTEN_READY=")], args)
            with open(os.path.join(tmp, "peer")) as f:
                peer = f.read()
            self.assertEqual(str(enrol["bound"]), peer, "the harness was not given the port the listener bound")
            self.assertTrue(exits_within(enrol["child"], 5), "the listener's child survived")

    def test_listener_that_never_publishes_fails_the_recipe_at_once(self):
        import json
        with tempfile.TemporaryDirectory() as tmp:
            began = time.monotonic()
            try:
                run = run_recipe(tmp, publish=False, timeout=30)
            except subprocess.TimeoutExpired:
                self.fail("the recipe hung on a listener that exited before it published its port")
            took = time.monotonic() - began
            self.assertNotEqual(0, run.returncode, run.stdout + run.stderr)
            self.assertIn("before it published its port", run.stdout)
            self.assertIn("rc=4", run.stdout)
            self.assertLess(took, 10, "the recipe did not fail promptly")
            self.assertFalse(os.path.exists(os.path.join(tmp, "peer")), "the harness ran with no port")
            with open(os.path.join(tmp, "enrol.json")) as f:
                self.assertIn("DEVICE=127.0.0.1:0", json.load(f)["args"])

    def test_concurrent_rehearsals_each_reach_their_own_listener(self):
        """Two rehearsals in one BUILD_DIR (#1607): the first listener binds
        late, after the second has published, and each harness is still handed
        its own listener's port, each run writing its own log."""
        import json
        with tempfile.TemporaryDirectory() as root:
            build = os.path.join(root, "build")
            gate = os.path.join(root, "gate")
            runs = []
            for name in ("a", "b"):
                tmp = os.path.join(root, name)
                os.mkdir(tmp)
                args, env = recipe(tmp, publish=True, build=build, gate=gate if name == "a" else None)
                runs.append((tmp, subprocess.Popen(args, cwd=REPO, env=env, stdout=subprocess.PIPE,
                                                   stderr=subprocess.STDOUT, text=True)))
                if name == "a":
                    # Run a is held in its listener before it binds.
                    reached = lambda: open(gate + ".reached").read()
                    if not within(60, reached):
                        runs[0][1].kill()
                        self.fail("the first rehearsal never reached its listener")
            outs = {}
            # Run b publishes and finishes while a is held; only then is a
            # released, so the first listener binds after the second published.
            for tmp, proc in reversed(runs):
                try:
                    outs[tmp], _ = proc.communicate(timeout=60)
                except subprocess.TimeoutExpired:
                    for _, p in runs:
                        p.kill()
                    self.fail("a rehearsal waited on a listener no harness reached")
                if proc is runs[1][1]:
                    release = lambda: open(gate, "w").close()
                    if not within(60, release):
                        runs[0][1].kill()
                        self.fail("the first rehearsal left its listener before it was released")
            logs = []
            for tmp, _ in runs:
                out = outs[tmp]
                self.assertIn("harness rc=3", out)
                logs += [ln.rsplit("(log: ", 1)[1] for ln in out.splitlines() if "harness rc=" in ln]
                with open(os.path.join(tmp, "enrol.json")) as f:
                    bound = json.load(f)["bound"]
                with open(os.path.join(tmp, "peer")) as f:
                    self.assertEqual(str(bound), f.read(), "a harness was handed another rehearsal's port")
            self.assertEqual(2, len(set(logs)), "the rehearsals shared a log: %r" % logs)


class TestP256StagesSettings(unittest.TestCase):
    def test_no_caller_threshold_reaches_the_probe(self):
        """p256-stages-exec runs the probe with no caller-chosen pass/fail
        threshold: P256_STAGES_LIMIT_MS is gone, and the run's only bound is
        the harness's own cycle cap."""
        env = {k: v for k, v in os.environ.items() if k not in SCRUB}
        with tempfile.TemporaryDirectory() as tmp:
            run = subprocess.run(["make", "-n", "--no-print-directory", "BOARD=atmega2560",
                                  "p256-stages-exec", "P256_STAGES_LIMIT_MS=98765",
                                  "BUILD_DIR=" + os.path.join(tmp, "build")],
                                 cwd=REPO, env=env, capture_output=True, text=True, timeout=60)
        self.assertEqual(0, run.returncode, run.stdout + run.stderr)
        line = [ln for ln in run.stdout.splitlines() if "p256_stages_harness " in ln and "p256_stages.elf" in ln]
        self.assertTrue(line, run.stdout)
        self.assertNotIn("98765", line[-1])
        self.assertTrue(line[-1].rstrip().endswith("p256_stages.elf"), line[-1])


    def test_a_header_the_probe_includes_rebuilds_the_image(self):
        """The probe's ELF rule records the headers its sources include
        (-MM, #1607) and reads them back: an image older than such a header
        is out of date, so p256-stages-run never times a stale image."""
        env = {k: v for k, v in os.environ.items() if k not in SCRUB}
        with tempfile.TemporaryDirectory() as tmp:
            build = os.path.join(tmp, "build")
            show = subprocess.run(["make", "-n", "--no-print-directory", "BOARD=atmega2560",
                                   "p256-stages-exec", "BUILD_DIR=" + build],
                                  cwd=REPO, env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(0, show.returncode, show.stdout + show.stderr)
            deps = [ln for ln in show.stdout.splitlines() if " -MM " in ln and "p256_stages.elf" in ln]
            self.assertTrue(deps, "the ELF rule records no header dependencies:\n" + show.stdout)
            elf = deps[-1].split(" -MT ", 1)[1].split(" ", 1)[0]
            os.makedirs(os.path.dirname(elf))
            with open(elf, "w"):
                pass
            header = os.path.join(tmp, "alias_tmpl_v1.h")
            with open(header, "w"):
                pass
            with open(elf + ".d", "w") as f:
                f.write("%s: %s\n%s:\n" % (elf, header, header))
            ahead = time.time() + 60
            os.utime(header, (ahead, ahead))
            q = subprocess.run(["make", "-q", "--no-print-directory", "BOARD=atmega2560", elf,
                                "BUILD_DIR=" + build],
                               cwd=REPO, env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(1, q.returncode, "an image older than a header it includes is up to date: " + q.stdout + q.stderr)
            os.utime(header, (ahead - 3600, ahead - 3600))
            q = subprocess.run(["make", "-q", "--no-print-directory", "BOARD=atmega2560", elf,
                                "BUILD_DIR=" + build],
                               cwd=REPO, env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(0, q.returncode, "the image is rebuilt with nothing newer: " + q.stdout + q.stderr)

    def test_a_header_the_vectors_include_rebuilds_each_image(self):
        """Each vector image is built with the AVR compiler; make then holds it
        up to date, and out of date once src/crypto/p256_scalar.h is newer
        (-W), so uecc-avr-vectors-exec never runs a stale image."""
        env = {k: v for k, v in os.environ.items() if k not in SCRUB}
        with tempfile.TemporaryDirectory() as tmp:
            build = os.path.join(tmp, "build")
            for level in ("1", "2"):
                with self.subTest(level=level):
                    elf = os.path.join(build, "bench", "uecc-avr-vectors", "uecc_avr_vectors-%s.elf" % level)

                    def make(*args):
                        return subprocess.run(["make", "--no-print-directory", "BOARD=atmega2560",
                                               "BUILD_DIR=" + build, *args, elf],
                                              cwd=REPO, env=env, capture_output=True, text=True, timeout=120)

                    run = make()
                    self.assertEqual(0, run.returncode, run.stdout + run.stderr)
                    q = make("-q")
                    self.assertEqual(0, q.returncode, "the image is rebuilt with nothing newer: " + q.stdout + q.stderr)
                    q = make("-q", "-W", "src/crypto/p256_scalar.h")
                    self.assertEqual(1, q.returncode, "an image older than a header it includes is up to date: " + q.stdout + q.stderr)


class TestBootHarnessLauncher(unittest.TestCase):
    def test_absolute_build_dir_runs_the_built_harness(self):
        """boot-harness-run and boot-release-image-run call the harness at
        $(BOOT_INT_DIR) as made: with an absolute BUILD_DIR a "./" prefix
        names a path under the repository that was never built."""
        env = {k: v for k, v in os.environ.items() if k not in SCRUB}
        with tempfile.TemporaryDirectory() as tmp:
            build = os.path.join(tmp, "build")
            for goal in ("boot-harness-run", "boot-release-image-run"):
                run = subprocess.run(["make", "-n", "--no-print-directory", "BOARD=atmega2560", goal,
                                      "BOOT_TIER=soft", "BOOT_MEASURE=soft", "BOOT_SIG=p256-soft",
                                      "BOOT_OTA=0", "BOOT_STORE=0", "ETH=0", "CRYPTO=soft",
                                      "BUILD_DIR=" + build,
                                      # The recorded v$(VERSION) image is in the tree: record into an empty directory.
                                      "BOOT_RELEASE_IMAGES_DIR=" + os.path.join(tmp, "images"),
                                      # The images are not this test's: taken as made, never rebuilt.
                                      "BOOT_TARGET=" + os.path.join(tmp, "boot"), "TARGET=" + os.path.join(tmp, "app"),
                                      "-o", os.path.join(tmp, "boot.elf"), "-o", os.path.join(tmp, "app.elf")],
                                     cwd=REPO, env=env, capture_output=True, text=True, timeout=60)
                self.assertEqual(0, run.returncode, run.stdout + run.stderr)
                harness = os.path.join(build, "integration", "atmega2560", "boot_harness")
                runs = [ln.strip() for ln in run.stdout.splitlines() if ln.strip().split(" ", 1)[0].endswith("/boot_harness")]
                self.assertTrue(runs, "%s: no harness run in\n%s" % (goal, run.stdout))
                for ln in runs:
                    self.assertEqual(harness, ln.split(" ", 1)[0], goal + ": " + ln)
                    self.assertTrue(os.path.isabs(ln.split(" ", 1)[0]))


class TestBootReleaseImage(unittest.TestCase):
    """boot-release-image takes the release's name and never replaces a
    recorded image: no avr-gcc or simavr runs (make -n, or a refusal before
    anything is built)."""

    def make(self, tmp, goal, *args):
        env = {k: v for k, v in os.environ.items() if k not in SCRUB}
        return subprocess.run(["make", "-n", "--no-print-directory", "BOARD=atmega2560", goal,
                               "BOOT_TIER=soft", "BOOT_MEASURE=soft", "BOOT_SIG=p256-soft",
                               "BOOT_OTA=0", "BOOT_STORE=0", "ETH=0", "CRYPTO=soft",
                               "BUILD_DIR=" + os.path.join(tmp, "build"),
                               "BOOT_RELEASE_IMAGES_DIR=" + os.path.join(tmp, "images"),
                               "BOOT_TARGET=" + os.path.join(tmp, "boot"), "TARGET=" + os.path.join(tmp, "app"),
                               "-o", os.path.join(tmp, "boot.elf"), "-o", os.path.join(tmp, "app.elf")] + list(args),
                              cwd=REPO, env=env, capture_output=True, text=True, timeout=60)

    def test_an_existing_image_is_refused_and_kept(self):
        for goal in ("boot-release-image", "boot-release-image-run"):
            with tempfile.TemporaryDirectory() as tmp:
                os.mkdir(os.path.join(tmp, "images"))
                path = os.path.join(tmp, "images", "v9.9.9-atmega2560-store.bin")
                body = bytes(range(256)) * 4
                with open(path, "wb") as f:
                    f.write(body)
                run = self.make(tmp, goal, "RELEASE=v9.9.9")
                self.assertNotEqual(0, run.returncode, goal + ": " + run.stdout)
                self.assertIn(path, run.stderr)
                self.assertIn("never replaced", run.stderr)
                self.assertIn("RELEASE=<tag>", run.stderr)
                self.assertNotIn("boot_harness", run.stdout, goal + ": built before the refusal")
                with open(path, "rb") as f:
                    self.assertEqual(body, f.read(), goal + ": the recorded image changed")

    def test_a_new_name_reaches_the_harness(self):
        with tempfile.TemporaryDirectory() as tmp:
            run = self.make(tmp, "boot-release-image-run", "RELEASE=v9.9.9")
            self.assertEqual(0, run.returncode, run.stdout + run.stderr)
            want = os.path.join(tmp, "images", "v9.9.9-atmega2560-store.bin")
            runs = [ln.split() for ln in run.stdout.splitlines() if ln.strip().split(" ", 1)[0].endswith("/boot_harness")]
            self.assertTrue(runs, run.stdout)
            self.assertEqual(want, runs[-1][-1])
            self.assertEqual("image", runs[-1][-2])

    def test_a_bad_name_is_refused(self):
        for name in ("9.9.9", "v9/9", "x/v9", ""):
            with tempfile.TemporaryDirectory() as tmp:
                run = self.make(tmp, "boot-release-image-run", "RELEASE=" + name)
                self.assertNotEqual(0, run.returncode, repr(name) + ": " + run.stdout)
                self.assertIn("RELEASE=<tag>", run.stderr, repr(name))
                self.assertNotIn("boot_harness", run.stdout, repr(name))


if __name__ == "__main__":
    unittest.main()
