/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

/*
 * ESP32-P4 bootloader: layer 0's gate and rollback floor in iram_loader_seg.
 *
 * IDF's bootloader.ld names none of layer 0's objects, so their .text falls to
 * .iram.text in iram_seg (0x2d00 bytes on the P4), the small region that also
 * takes the ROM ECDSA patch, cpu_region_protect and the bootloader's init.
 * With the tfw_floor record (l0_floor.c, l0_floor_store.c) it overflowed by
 * 430 bytes, and ld then truncated pmu_param.c's compressed jumps into
 * efuse_hal (R_RISCV_RVC_JUMP). iram_loader_seg (0x7000) had 0x778 bytes free,
 * so l0_gate.c, l0_floor.c and l0_floor_store.c (about 1.1 KiB of code) move
 * there whole: nothing in them is dropped, and they still run from IRAM, as
 * all bootloader code does (the bootloader maps no flash text).
 *
 * They go last in iram_loader_seg, behind IDF's .iram_loader.text, as #1397
 * put the C3's callees (layer0.ld). boot_l0.c, in iram_seg, calls them: at the
 * start of iram_loader_seg they would sit within c.jal reach of iram_seg's
 * end, where ld relaxes calls and then moves their callers away as it shrinks
 * the code in front of them (R_RISCV_RVC_JUMP truncated, #1318/#1373/#1397).
 * Behind IDF's code they are the whole of .iram_loader.text away from
 * iram_seg, so every call from there stays a 4-byte jal however layer 0
 * grows.
 *
 * As layer0.ld on the C3, ld reads this script before bootloader.ld
 * (CMakeLists.txt), so this output section is the first to match these input
 * sections; ld maps input sections before it acts on INSERT, and INSERT AFTER
 * .iram_loader.text then lays the section out behind IDF's, in the same
 * region. Its start is aligned (ALIGN on the section, not inside it): it is a
 * segment of its own in the bootloader image, and the ROM refuses a segment
 * that loads at an address that is not word-aligned, which .iram_loader.text's
 * end need not be. iram_loader_seg is where the app never loads (its memory
 * map ends at bootloader_iram_loader_seg_start, bootloader.ld's ASSERT on it).
 *
 * iram_loader_seg is declared once, by bootloader.ld's MEMORY, and this script
 * never names it as a region: read first, a "> iram_loader_seg" here made ld
 * create the region undeclared, and bootloader.ld then redeclared it
 * (DS-11412). So the section takes an address, the end of .iram_loader.text
 * rounded up to 16 bytes, as layer0.ld's does, and its LMA is that address.
 * The ASSERT keeps the bound "> iram_loader_seg" kept: ORIGIN and LENGTH are
 * evaluated once every script is read and declare nothing.
 */
SECTIONS
{
  .iram_loader.text.l0 ALIGN (ADDR (.iram_loader.text) + SIZEOF (.iram_loader.text), 16) : ALIGN (16)
  {
    *libmain.a:l0_gate.*(.literal .text .literal.* .text.*)
    *libmain.a:l0_floor.*(.literal .text .literal.* .text.*)
    *libmain.a:l0_floor_store.*(.literal .text .literal.* .text.*)
  }
  ASSERT (ADDR (.iram_loader.text.l0) + SIZEOF (.iram_loader.text.l0)
          <= ORIGIN (iram_loader_seg) + LENGTH (iram_loader_seg),
          "layer0_p4.ld: .iram_loader.text.l0 overflows iram_loader_seg")
}
INSERT AFTER .iram_loader.text;
