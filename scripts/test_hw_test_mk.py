"""What hw-test and hw-enroll refuse before they reach a board.

The STM32H5 boards' rows reset them through their ST-LINK (HW_RESET_<board> in
mk/go.mk). PORT names only the VCOM, so the reset command must name the
probe, CM_PROBE_SERIAL, or with two ST-LINKs attached it could reset the other
board. Checked through `make -n hw-test` and through the refusals, which run
before the port is opened, so no board is needed.

hw-enroll HW_TFM=1 enrols a board that never sends its DeviceID key, so it
needs that key and, for a control plane, the key's certificate. GO is a script
that prints what it was handed, so no board is needed here either.
"""

import os
import subprocess
import tempfile
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# Not a port on any host: every run here stops before a row would open it.
PORT = "absent-port"
# The boards whose serial line resets nothing: their ST-LINK's VCOM.
ST_LINK_BOARDS = ("stm32h573i-dk", "nucleo-h563zi")


def make(*args):
    """Run make in the repository, quietly; return (rc, stdout + stderr)."""
    p = subprocess.run(
        ["make", "-s", "--no-print-directory", *args],
        cwd=REPO, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        check=False)
    return p.returncode, p.stdout


class HwTestResetNamesTheProbe(unittest.TestCase):

    def test_dry_run_resets_the_named_probe(self):
        for board in ST_LINK_BOARDS:
            with self.subTest(board=board):
                rc, out = make("-n", "hw-test", f"BOARD={board}",
                               f"PORT={PORT}", "CM_PROBE_SERIAL=PROBE-A1")
                self.assertEqual(rc, 0, out)
                self.assertIn("TFW_HW_RESET='cmd:STM32_Programmer_CLI -c port=SWD "
                              "sn=PROBE-A1 mode=HOTPLUG -rst'", out)

    def test_default_reset_without_a_probe_is_refused(self):
        for board in ST_LINK_BOARDS:
            with self.subTest(board=board):
                rc, out = make("hw-test", f"BOARD={board}", f"PORT={PORT}")
                self.assertNotEqual(rc, 0, out)
                self.assertIn("REFUSED", out)
                self.assertIn("CM_PROBE_SERIAL=<serial>", out)

    def test_probe_serial_that_is_not_a_word_is_refused(self):
        rc, out = make("hw-test", "BOARD=stm32h573i-dk", f"PORT={PORT}",
                       "CM_PROBE_SERIAL=a;b")
        self.assertNotEqual(rc, 0, out)
        self.assertIn("is not letters, digits, - and _", out)

    def test_named_probe_passes_to_the_port_check(self):
        rc, out = make("hw-test", "BOARD=stm32h573i-dk", f"PORT={PORT}",
                       "CM_PROBE_SERIAL=PROBE-A1")
        self.assertNotEqual(rc, 0, out)
        self.assertNotIn("REFUSED", out)
        self.assertIn(f"{PORT} does not exist", out)

    def test_given_reset_needs_no_probe(self):
        rc, out = make("hw-test", "BOARD=stm32h573i-dk", f"PORT={PORT}",
                       "HW_RESET=cmd:true")
        self.assertNotEqual(rc, 0, out)
        self.assertNotIn("REFUSED", out)
        self.assertIn(f"{PORT} does not exist", out)

    def test_tcp_port_takes_no_default_reset_and_no_probe(self):
        # PORT=tcp: is the ETH_MAC=1 image's wire: no probe reset by default,
        # so no CM_PROBE_SERIAL demanded; the rows dial the board as it runs.
        tcp = "tcp:board:21574"
        rc, out = make("hw-test", "BOARD=stm32h573i-dk", f"PORT={tcp}",
                       "GO=true")
        self.assertEqual(rc, 0, out)
        self.assertNotIn("REFUSED", out)
        rc, out = make("-n", "hw-test", "BOARD=stm32h573i-dk", f"PORT={tcp}")
        self.assertEqual(rc, 0, out)
        self.assertIn(f"TFW_HW_PORT={tcp} ", out)
        self.assertIn("TFW_HW_RESET=''", out)
        self.assertNotIn("STM32_Programmer_CLI", out)

    def test_tcp_port_runs_a_given_reset(self):
        rc, out = make("-n", "hw-test", "BOARD=stm32h573i-dk",
                       "PORT=tcp:board:21574", "HW_RESET=cmd:true")
        self.assertEqual(rc, 0, out)
        self.assertIn("TFW_HW_RESET='cmd:true'", out)

    def test_tcp_listen_port_takes_no_default_reset_and_no_probe(self):
        # PORT=tcp-listen:<host-port>: the Go side listens and the board dials
        # in; like tcp:, no probe reset by default and no serial-path check.
        port = "tcp-listen:21574"
        rc, out = make("hw-test", "BOARD=stm32h573i-dk", f"PORT={port}",
                       "GO=true")
        self.assertEqual(rc, 0, out)
        self.assertNotIn("REFUSED", out)
        self.assertNotIn("does not exist", out)
        rc, out = make("-n", "hw-test", "BOARD=stm32h573i-dk", f"PORT={port}")
        self.assertEqual(rc, 0, out)
        self.assertIn(f"TFW_HW_PORT={port} ", out)
        self.assertIn("TFW_HW_RESET=''", out)
        self.assertNotIn("STM32_Programmer_CLI", out)

    def test_tcp_listen_port_runs_a_given_reset(self):
        rc, out = make("hw-test", "BOARD=stm32h573i-dk",
                       "PORT=tcp-listen:21574", "HW_RESET=cmd:true", "GO=true")
        self.assertEqual(rc, 0, out)
        self.assertNotIn("does not exist", out)
        rc, out = make("-n", "hw-test", "BOARD=stm32h573i-dk",
                       "PORT=tcp-listen:21574", "HW_RESET=cmd:true")
        self.assertEqual(rc, 0, out)
        self.assertIn("TFW_HW_RESET='cmd:true'", out)


class HwEnrollOnATfmBoard(unittest.TestCase):

    DEVICEID = "DEVICEID=" + "5a" * 64
    DIRECTORY = "ACME_DIRECTORY=https://acme.example/directory"

    def enroll(self, *args):
        """make hw-enroll with a GO that prints its two TF-M inputs."""
        with tempfile.TemporaryDirectory() as tmp:
            go = os.path.join(tmp, "go")
            with open(go, "w", encoding="utf-8") as f:
                f.write('#!/bin/sh\necho "GO tfm=[$TFW_HW_TFM] '
                        'cert=[$TFW_HW_DEVICEID_CERT]"\n')
            os.chmod(go, 0o755)
            return make("hw-enroll", "DEVICE=192.0.2.1:7000", f"GO={go}",
                        f"HW_ENROLL_RECORDS={tmp}/records", *args)

    def test_hw_enroll_on_a_tfm_board_needs_its_deviceid_certificate(self):
        rc, out = self.enroll("HW_TFM=1", self.DEVICEID, self.DIRECTORY,
                              "DEVICEID_CERT=")
        self.assertNotEqual(rc, 0, out)
        self.assertIn("hw-enroll: REFUSED. ", out)
        self.assertIn("DEVICEID_CERT=<pem>", out)
        self.assertNotIn("GO tfm", out)

        rc, out = self.enroll("HW_TFM=1", self.DEVICEID, self.DIRECTORY,
                              "DEVICEID_CERT=board.pem")
        self.assertEqual(rc, 0, out)
        self.assertIn(f"GO tfm=[1] cert=[{REPO}/board.pem]", out)

    def test_the_certificate_may_be_left_out_without_a_control_plane(self):
        rc, out = self.enroll("HW_TFM=1", self.DEVICEID, "ACME_DIRECTORY=",
                              "DEVICEID_CERT=")
        self.assertEqual(rc, 0, out)
        self.assertIn("GO tfm=[1] cert=[]", out)

    def test_a_tfm_board_needs_its_deviceid(self):
        rc, out = self.enroll("HW_TFM=1", "DEVICEID=", self.DIRECTORY,
                              "DEVICEID_CERT=board.pem")
        self.assertNotEqual(rc, 0, out)
        self.assertIn("hw-enroll: REFUSED. ", out)
        self.assertIn("DEVICEID=<hex X||Y>", out)
        self.assertNotIn("GO tfm", out)

    def test_the_certificate_path_arrives_as_written(self):
        for path in ("/a b/it's.pem", '/"; echo ran; ".pem', "/a$b.pem"):
            with self.subTest(path=path):
                rc, out = self.enroll("HW_TFM=1", self.DEVICEID, self.DIRECTORY,
                                      f"DEVICEID_CERT={path}")
                self.assertEqual(rc, 0, out)
                self.assertIn(f"GO tfm=[1] cert=[{path}]\n", out)

    def test_another_board_needs_neither(self):
        for tfm in ((), ("HW_TFM=0",)):
            with self.subTest(tfm=tfm):
                rc, out = self.enroll(*tfm, "DEVICEID=", self.DIRECTORY,
                                      "DEVICEID_CERT=")
                self.assertEqual(rc, 0, out)
                self.assertIn("GO tfm=[] cert=[]", out)


if __name__ == "__main__":
    unittest.main()
