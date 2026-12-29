# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for scripts/tfm-fwu-facts.sh (make scripts-test).

Each case writes the api_ns tree a TF-M build exports, in the forms TF-M's
templates give it, changes one thing in it and runs the real script on it. No
network, no TF-M, no Arm toolchain. scripts/test_tfm_build.py writes the same
tree for the build that runs the script.
"""

import os
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "tfm-fwu-facts.sh")

SPE_CONFIG = """\
set(TFM_PARTITION_FIRMWARE_UPDATE       ON)
set(MCUBOOT_IMAGE_NUMBER                2           CACHE STRING "Number of images")
set(MCUBOOT_UPGRADE_STRATEGY            "SWAP_USING_SCRATCH" CACHE STRING "Strategy")
"""

UPDATE_H = """\
#include "psa/fwu_config.h"

#define PSA_FWU_READY      0u
#define PSA_FWU_WRITING    1u
#define PSA_FWU_CANDIDATE  2u
#define PSA_FWU_STAGED     3u
#define PSA_FWU_FAILED     4u
#define PSA_FWU_TRIAL      5u
#define PSA_FWU_REJECTED   6u
#define PSA_FWU_UPDATED    7u

/** The largest block of psa_fwu_write(). */
#define PSA_FWU_MAX_WRITE_SIZE TFM_CONFIG_FWU_MAX_WRITE_SIZE

/**
 * After psa_fwu_reject() or psa_fwu_cancel(), call psa_fwu_clean().
 */
psa_status_t psa_fwu_query(psa_fwu_component_t component,
                           psa_fwu_component_info_t *info);
psa_status_t psa_fwu_start(psa_fwu_component_t component,
                           const void *manifest, size_t manifest_size);
psa_status_t psa_fwu_write(psa_fwu_component_t component, size_t image_offset,
                           const void *block, size_t block_size);
psa_status_t psa_fwu_finish(psa_fwu_component_t component);
psa_status_t psa_fwu_cancel(psa_fwu_component_t component);
psa_status_t psa_fwu_clean(psa_fwu_component_t component);
psa_status_t psa_fwu_install(void);
psa_status_t psa_fwu_request_reboot(void);
psa_status_t psa_fwu_reject(psa_status_t error);
psa_status_t psa_fwu_accept(void);
"""

FWU_CONFIG_H = """\
#define TFM_CONFIG_FWU_MAX_WRITE_SIZE   1024
#define FWU_COMPONENT_ID_SECURE         (0U)
#define FWU_COMPONENT_ID_NONSECURE      (1U)
"""

CALLS = ("query", "start", "write", "finish", "cancel", "clean", "install",
         "request_reboot", "reject", "accept")


def write_export(work, spe_config=SPE_CONFIG, update_h=UPDATE_H, fwu_config_h=FWU_CONFIG_H):
    """Writes the exported tree under WORK; a file given as None is left out."""
    api = os.path.join(work, "build", "api_ns")
    psa = os.path.join(api, "interface", "include", "psa")
    for path, body in ((os.path.join(api, "cmake", "spe_config.cmake"), spe_config),
                       (os.path.join(psa, "update.h"), update_h),
                       (os.path.join(psa, "fwu_config.h"), fwu_config_h)):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        if body is not None:
            with open(path, "w", encoding="utf-8") as f:
                f.write(body)


class TfmFwuFactsTest(unittest.TestCase):
    def run_script(self, **export):
        with tempfile.TemporaryDirectory() as work:
            write_export(work, **export)
            return subprocess.run(["bash", SCRIPT, work], capture_output=True, text=True,
                                  timeout=60)

    def assert_refused(self, fact, **export):
        proc = self.run_script(**export)
        self.assertEqual(proc.returncode, 1, proc.stdout)
        self.assertIn(fact, proc.stderr)
        self.assertEqual(proc.stdout, "")

    def changed(self, text, old, new):
        self.assertEqual(text.count(old), 1, old)
        return text.replace(old, new)

    def test_passes_a_build_with_the_service_and_a_reverting_strategy(self):
        for strategy in ("SWAP_USING_SCRATCH", "SWAP_USING_MOVE"):
            with self.subTest(strategy=strategy):
                proc = self.run_script(
                    spe_config=self.changed(SPE_CONFIG, "SWAP_USING_SCRATCH", strategy))
                self.assertEqual(proc.returncode, 0, proc.stderr)
                self.assertEqual(
                    proc.stdout,
                    "firmware update: partition on, %s, 2 images, "
                    "the non-secure image is component 1\n"
                    "psa/update.h: 10 calls, states READY=0 WRITING=1 CANDIDATE=2 STAGED=3 "
                    "FAILED=4 TRIAL=5 REJECTED=6 UPDATED=7, largest write 1024 bytes\n" % strategy)

    def test_refuses_a_build_without_the_partition(self):
        for value in ("OFF", "maybe"):
            with self.subTest(value=value):
                self.assert_refused(
                    "TFM_PARTITION_FIRMWARE_UPDATE is %s" % value,
                    spe_config=self.changed(SPE_CONFIG, " ON)", " %s)" % value))

    def test_refuses_an_overwrite_only_build(self):
        # The strategies that cannot revert here, and one the script does not know.
        for strategy in ("OVERWRITE_ONLY", "DIRECT_XIP", "RAM_LOAD", "SWAP_BY_LUCK"):
            with self.subTest(strategy=strategy):
                self.assert_refused(
                    "MCUBOOT_UPGRADE_STRATEGY is %s" % strategy,
                    spe_config=self.changed(SPE_CONFIG, "SWAP_USING_SCRATCH", strategy))

    def test_refuses_a_header_that_lacks_a_call(self):
        for call in CALLS:
            with self.subTest(call=call):
                name = "psa_status_t psa_fwu_%s(" % call
                self.assert_refused("psa_fwu_%s is not declared" % call,
                                    update_h=self.changed(UPDATE_H, name, "/* gone */ void f("))

    def test_refuses_a_configuration_that_lacks_a_setting(self):
        for line in SPE_CONFIG.splitlines(True):
            name = line[len("set("):].split()[0]
            with self.subTest(name=name):
                self.assert_refused("%s is not in" % name,
                                    spe_config=self.changed(SPE_CONFIG, line, ""))
                self.assert_refused("%s has no value" % name,
                                    spe_config=self.changed(SPE_CONFIG, line, "set(%s )\n" % name))

    def test_refuses_a_non_secure_image_that_is_no_component(self):
        self.assert_refused("MCUBOOT_IMAGE_NUMBER is 1",
                            spe_config=self.changed(SPE_CONFIG, " 2 ", " 1 "))
        self.assert_refused("FWU_COMPONENT_ID_NONSECURE is not defined",
                            fwu_config_h=self.changed(FWU_CONFIG_H, "ID_NONSECURE", "ID_FULL"))

    def test_refuses_a_header_that_lacks_a_state(self):
        for state in ("READY", "WRITING", "CANDIDATE", "STAGED", "FAILED", "TRIAL", "REJECTED",
                      "UPDATED"):
            with self.subTest(state=state):
                self.assert_refused("PSA_FWU_%s is not defined" % state,
                                    update_h=self.changed(UPDATE_H, "define PSA_FWU_%s " % state,
                                                          "define PSA_FWU_OTHER "))

    def test_refuses_a_largest_write_that_is_no_size(self):
        size = "FWU_MAX_WRITE_SIZE   1024"
        for new, fact in (("FWU_MAX_WRITE_SIZE", "TFM_CONFIG_FWU_MAX_WRITE_SIZE has no value"),
                          ("FWU_MAX_WRITE_SIZE 0", "PSA_FWU_MAX_WRITE_SIZE is 0"),
                          ("FWU_MAX_WRITE_SIZE BIG", "PSA_FWU_MAX_WRITE_SIZE is BIG"),
                          ("FWU_OTHER 1024", "TFM_CONFIG_FWU_MAX_WRITE_SIZE is not defined")):
            with self.subTest(new=new):
                self.assert_refused(fact, fwu_config_h=self.changed(FWU_CONFIG_H, size, new))

    def test_refuses_a_missing_file(self):
        self.assert_refused("no exported configuration", spe_config=None)
        self.assert_refused("no installed header", update_h=None)

    def test_no_work_directory_is_a_usage_error(self):
        proc = subprocess.run(["bash", SCRIPT], capture_output=True, text=True, timeout=60)
        self.assertEqual(proc.returncode, 1)
        self.assertIn("usage: tfm-fwu-facts.sh WORK", proc.stderr)


if __name__ == "__main__":
    unittest.main()
