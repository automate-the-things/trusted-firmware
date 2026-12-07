# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Tests of scripts/tfm-secure-check.sh, the TF-M secure build's size check
(row #608, slice 7): a stub readelf prints program headers, and a link map
beside each image names the regions they are checked against."""

import os
import subprocess
import tempfile
import textwrap
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "tfm-secure-check.sh")

# The shape of GNU ld's map: the regions, then the memory map.
MAP = textwrap.dedent("""\
    Archive member included to satisfy reference by file (symbol)

    Memory Configuration

    Name             Origin             Length             Attributes
    FLASH            0x0c014400         0x00001000         xr
    VENEERS          0x0c015400         0x00000100         xr
    RAM              0x30000000         0x00000800         xrw
    *default*        0x00000000         0xffffffff

    Linker script and memory map

    LOAD something.o
    FLASH            0x0c099999         0x00000010
    """)


def headers(*loads):
    """readelf -lW output with one LOAD line per (vaddr, paddr, filesz, memsz)."""
    lines = [
        "",
        "Elf file type is EXEC (Executable file)",
        "Entry point 0xc014401",
        "There are 3 program headers, starting at offset 52",
        "",
        "Program Headers:",
        "  Type           Offset   VirtAddr   PhysAddr   FileSiz MemSiz  Flg Align",
    ]
    for vaddr, paddr, filesz, memsz in loads:
        lines.append(
            f"  LOAD           0x010000 {vaddr:#010x} {paddr:#010x} {filesz:#07x} {memsz:#07x} RW  0x10000"
        )
    lines.append("  GNU_STACK      0x000000 0x00000000 0x00000000 0x00000 0x00000 RW  0x10")
    return "\n".join(lines) + "\n"


class TfmSecureCheck(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name
        self.readelf = os.path.join(self.dir, "readelf")
        self.axf = os.path.join(self.dir, "tfm_s.axf")

    def tearDown(self):
        self.tmp.cleanup()

    def image(self, out, mapped=MAP, axf=None):
        axf = axf or self.axf
        with open(axf, "w") as f:
            f.write("elf")
        if mapped is not None:
            with open(axf[: -len(".axf")] + ".map", "w") as f:
                f.write(mapped)
        hdr = axf + ".hdr"
        with open(hdr, "w") as f:
            f.write(out)
        # The stub prints the headers of the image it is given.
        with open(self.readelf, "w") as f:
            f.write('#!/bin/sh\n[ "$1" = -lW ] || exit 9\ncat "$2.hdr"\n')
        os.chmod(self.readelf, 0o755)
        return axf

    def run_check(self, *axfs):
        env = dict(os.environ, READELF=self.readelf)
        return subprocess.run(
            ["bash", SCRIPT, *(axfs or (self.axf,))],
            capture_output=True, text=True, env=env, check=False,
        )

    def test_within_every_region_passes(self):
        # code in flash; .data loaded from flash, run in RAM; .bss in RAM.
        self.image(headers(
            (0x0C014400, 0x0C014400, 0xC00, 0xC00),
            (0x30000000, 0x0C015000, 0x100, 0x100),
            (0x30000100, 0x30000100, 0x0, 0x700),
            (0x0C015400, 0x0C015400, 0x20, 0x20),
        ))
        r = self.run_check()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("FLASH", r.stdout)
        self.assertIn("3328 of     4096", r.stdout)  # 0xC00 + 0x100 .data image
        self.assertIn("2048 of     2048", r.stdout)  # RAM exactly full
        self.assertIn("VENEERS", r.stdout)

    def test_flash_over_its_region_fails(self):
        self.image(headers(
            (0x0C014400, 0x0C014400, 0xF80, 0xF80),
            (0x30000000, 0x0C015380, 0x100, 0x100),
        ))
        r = self.run_check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("FLASH uses 4224 bytes, over its 4096", r.stderr)

    def test_ram_over_its_region_fails(self):
        self.image(headers(
            (0x0C014400, 0x0C014400, 0x100, 0x100),
            (0x30000000, 0x30000000, 0x0, 0x801),
        ))
        r = self.run_check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("RAM uses 2049 bytes, over its 2048", r.stderr)

    def test_segment_outside_every_region_fails(self):
        self.image(headers((0x20000000, 0x20000000, 0x10, 0x10)))
        r = self.run_check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("outside every region", r.stderr)

    def test_missing_map_fails(self):
        self.image(headers((0x0C014400, 0x0C014400, 0x10, 0x10)), mapped=None)
        r = self.run_check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("no link map", r.stderr)

    def test_map_without_regions_fails(self):
        self.image(headers((0x0C014400, 0x0C014400, 0x10, 0x10)),
                   mapped="Linker script and memory map\n")
        r = self.run_check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("names no memory region", r.stderr)

    def test_missing_image_fails(self):
        self.image(headers((0x0C014400, 0x0C014400, 0x10, 0x10)))
        r = self.run_check(os.path.join(self.dir, "bl2.axf"))
        self.assertEqual(r.returncode, 1)
        self.assertIn("no image", r.stderr)

    def test_no_load_segment_fails(self):
        self.image(headers())
        r = self.run_check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("no LOAD segment", r.stderr)

    def test_every_image_is_checked(self):
        # bl2 over, tfm_s within: both are reported and the check fails.
        ok = headers((0x0C014400, 0x0C014400, 0x10, 0x10))
        self.image(ok)
        bl2 = self.image(headers((0x0C014400, 0x0C014400, 0x1001, 0x1001)),
                         axf=os.path.join(self.dir, "bl2.axf"))
        r = self.run_check(bl2, self.axf)
        self.assertEqual(r.returncode, 1)
        self.assertIn("bl2.axf: FLASH uses 4097", r.stderr)
        self.assertIn("tfm_s.axf FLASH", r.stdout)


if __name__ == "__main__":
    unittest.main()
