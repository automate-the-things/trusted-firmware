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
 * They go last in iram_loader_seg, after IDF's .iram_loader.text, as layer0.ld
 * places the C3's callees (#1397): at the region's start they would push every
 * section bootloader.ld lays out after them, and a call from iram_seg into
 * one of those would no longer reach once ld relaxed it against the old
 * layout. Behind IDF's code they move nothing IDF places.
 *
 * ld reads this script before bootloader.ld (CMakeLists.txt), so its section
 * statement is the first to match these input sections: ld maps input
 * sections to output sections before it acts on INSERT, so no bootloader.ld
 * wildcard takes them. INSERT AFTER .iram_loader.text then lays the section
 * out behind IDF's, in the same region. Its start is aligned (ALIGN on the
 * section, not inside it): it becomes a segment of its own in the bootloader
 * image, and the ROM refuses an image whose segment loads at an address that
 * is not word-aligned, which .iram_loader.text's end need not be. The region
 * is declared by bootloader.ld, read after: ld warns that it is not yet
 * declared, then that bootloader.ld redeclares it, and the declaration
 * applies. The section stays in iram_loader_seg, where the app never loads
 * (its memory map ends at bootloader_iram_loader_seg_start, bootloader.ld's
 * ASSERT on it).
 */
SECTIONS
{
  .iram_loader.text.l0 : ALIGN (16)
  {
    *libmain.a:l0_gate.*(.literal .text .literal.* .text.*)
    *libmain.a:l0_floor.*(.literal .text .literal.* .text.*)
    *libmain.a:l0_floor_store.*(.literal .text .literal.* .text.*)
  } > iram_loader_seg
}
INSERT AFTER .iram_loader.text;
