"""`make clean` keeps what `make boot-flash` saved from an AVR part.

The EEPROM copy (BOOT_EEPROM_RESTORE=1) and the factory record
(BOOT_FIRST_FLASH=1) are the only copies of a part's state before a chip
erase. The recipes are in mk/arch/avr.mk and `clean` is in the Makefile.

No board and no avr-gcc: the stand-in `avrdude`, the boards and the make calls
are those of test_boot_flash_eesave.py, with a temporary BUILD_DIR. make runs
in a directory of links to the tree, because `clean` also removes `coverage`
from the directory it runs in.
"""

import subprocess
import unittest

import test_boot_flash_eesave as eesave


class CleanKeepsRecords(unittest.TestCase):

    def setUp(self):
        # The fixture alone: a part, the stand-in avrdude and a BUILD_DIR.
        self.bench = eesave.BootFlashEesave()
        self.bench.setUp()
        self.addCleanup(self.bench.tearDown)
        self.build = self.bench.build
        self.tree = self.bench.dir / "tree"
        self.tree.mkdir()
        for entry in eesave.ROOT.iterdir():
            if entry.name not in ("build", "coverage"):
                (self.tree / entry.name).symlink_to(entry)

    def files(self):
        return {p.relative_to(self.build): p.read_bytes()
                for p in self.build.rglob("*") if p.is_file()}

    def saved_then_cleaned(self, board, flag):
        """The files `make boot-flash <flag>=1` saved, checked to outlive `make clean`."""
        fuse, _, _ = self.bench.profile(board)
        self.bench.part(**{fuse: "0xff"})
        before = self.files()
        r = self.bench.boot_flash(board, f"{flag}=1")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        saved = {p: b for p, b in self.files().items() if p not in before}

        artefact = self.build / "artefact.o"
        artefact.write_bytes(b"built")
        r = subprocess.run(
            ["make", "--no-print-directory", "clean", f"BUILD_DIR={self.build}"],
            cwd=self.tree, env=self.bench.env, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertFalse(artefact.exists(), "make clean left a build artefact")

        after = self.files()
        for path, content in saved.items():
            self.assertEqual(after.get(path), content, f"make clean took {path}")
        return sorted(p.name for p in saved)

    def test_clean_keeps_the_factory_record(self):
        for board in eesave.eesave_boards():
            with self.subTest(board=board):
                names = self.saved_then_cleaned(board, "BOOT_FIRST_FLASH")
                self.assertEqual(len(names), 3, names)
                for name, suffix in zip(names, (".eeprom.bin", ".flash.bin", ".mk")):
                    self.assertTrue(name.startswith(f"factory-{board}-"), name)
                    self.assertTrue(name.endswith(suffix), name)

    def test_clean_keeps_the_eeprom_copy(self):
        for board in eesave.eesave_boards():
            with self.subTest(board=board):
                names = self.saved_then_cleaned(board, "BOOT_EEPROM_RESTORE")
                self.assertEqual(len(names), 1, names)
                self.assertTrue(names[0].startswith(f"eeprom-{board}-"), names[0])
                self.assertTrue(names[0].endswith(".hex"), names[0])


if __name__ == "__main__":
    unittest.main()
