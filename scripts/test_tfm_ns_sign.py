# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for scripts/tfm-ns-sign.sh (make scripts-test).

The script runs the api_ns export's wrapper.py after a cd into the export
(#608 slice 9e), so every path it hands the wrapper must be absolute. A stub
WORK holds the export's spe_config.cmake, layout and key; a stub interpreter
records its working directory and arguments. No TF-M, no Python venv.
"""

import os
import shutil
import stat
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "tfm-ns-sign.sh")
SPE = {
    "MCUBOOT_IMAGE_NUMBER": "2",
    "MCUBOOT_IMAGE_VERSION_NS": "0.0.0+0",
    "MCUBOOT_ALIGN_VAL": "1",
    "BL2_HEADER_SIZE": "0x400",
    "MCUBOOT_SECURITY_COUNTER_NS": "1",
    "MCUBOOT_ENC_KEY_LEN": "128",
    "MCUBOOT_S_IMAGE_MIN_VER": "0.0.0+0",
}


class TestTfmNsSign(unittest.TestCase):
    def setUp(self):
        self.dir = os.path.realpath(tempfile.mkdtemp())
        self.cwd = self.path("cwd")
        self.work = self.path("relative")
        self.api = os.path.join(self.work, "build", "api_ns")
        self.log = self.path("log")
        for sub in ("cwd", "relative/venv/bin", "relative/build/api_ns/cmake",
                    "relative/build/api_ns/image_signing/scripts",
                    "relative/build/api_ns/image_signing/layout_files",
                    "relative/build/api_ns/image_signing/keys"):
            os.makedirs(self.path(sub))
        with open(os.path.join(self.api, "cmake", "spe_config.cmake"), "w") as f:
            for name, value in SPE.items():
                f.write(f'set({name} {value} CACHE STRING "")\n')
        with open(os.path.join(self.cwd, "tfw_ns.bin"), "wb") as f:
            f.write(b"\0")
        # A venv's bin/python is a symlink to the base interpreter; the venv
        # is only found when the interpreter is started by the link's name.
        self.stub(self.path("base-python"))
        self.venv_python = os.path.join(self.work, "venv", "bin", "python")
        os.symlink(self.path("base-python"), self.venv_python)

    def tearDown(self):
        shutil.rmtree(self.dir)

    def path(self, name):
        return os.path.join(self.dir, name)

    def stub(self, where):
        with open(where, "w") as f:
            f.write(f'#!/bin/sh\npwd > "{self.log}"\nprintf "%s\\n" "$0" "$@" >> "{self.log}"\n')
        os.chmod(where, stat.S_IRWXU)

    def run_script(self, work, **env):
        return subprocess.run([SCRIPT, work, "tfw_ns.bin", "out/tfw_ns_signed.bin"],
                              cwd=self.cwd, env=dict(os.environ, **env),
                              capture_output=True, text=True, timeout=30)

    def logged(self):
        with open(self.log) as f:
            return f.read().split("\n")

    def test_a_relative_work_signs_with_absolute_paths(self):
        got = self.run_script("../relative")
        self.assertEqual(got.returncode, 0, got.stderr)
        log = self.logged()
        self.assertEqual(log[0], os.path.join(self.api, "image_signing", "scripts"))
        self.assertEqual(log[2], "wrapper.py")
        self.assertEqual(log[log.index("--layout") + 1], os.path.join(
            self.api, "image_signing", "layout_files", "signing_layout_ns.o"))
        self.assertEqual(log[log.index("--key") + 1], os.path.join(
            self.api, "image_signing", "keys", "image_ns_signing_private_key.pem"))
        self.assertEqual(log[-3:-1], [os.path.join(self.cwd, "tfw_ns.bin"),
                                      os.path.join(self.cwd, "out", "tfw_ns_signed.bin")])

    def test_the_venv_interpreter_is_started_by_its_own_name(self):
        for python in (None, "../relative/venv/bin/python", self.venv_python):
            with self.subTest(TFM_PYTHON=python):
                env = {} if python is None else {"TFM_PYTHON": python}
                got = self.run_script("../relative", **env)
                self.assertEqual(got.returncode, 0, got.stderr)
                self.assertEqual(self.logged()[1], self.venv_python)

    def test_a_relative_interpreter_is_resolved_before_the_cd(self):
        self.stub(os.path.join(self.cwd, "py"))
        got = self.run_script("../relative", TFM_PYTHON="./py")
        self.assertEqual(got.returncode, 0, got.stderr)
        self.assertEqual(self.logged()[1:3], [os.path.join(self.cwd, "py"), "wrapper.py"])

    def test_a_work_without_an_export_is_refused(self):
        got = self.run_script("../nowhere")
        self.assertEqual(got.returncode, 1)
        self.assertIn("no api_ns export", got.stderr)


if __name__ == "__main__":
    unittest.main()
