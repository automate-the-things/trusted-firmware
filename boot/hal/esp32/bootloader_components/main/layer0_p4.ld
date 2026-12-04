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
 * As layer0.ld on the C3, ld reads this script before bootloader.ld
 * (CMakeLists.txt), so this output section is the first to match these input
 * sections and takes the start of iram_loader_seg, with IDF's
 * .iram_loader.text after it. The region is declared by bootloader.ld, read
 * after: ld warns that it is not yet declared, then that bootloader.ld
 * redeclares it, and the declaration applies. The section lies ahead of
 * _loader_text_start, where the app never loads (its memory map ends at
 * bootloader_iram_loader_seg_start, bootloader.ld's ASSERT on it).
 */
SECTIONS
{
  .iram_loader.text.l0 :
  {
    . = ALIGN (16);
    *libmain.a:l0_gate.*(.literal .text .literal.* .text.*)
    *libmain.a:l0_floor.*(.literal .text .literal.* .text.*)
    *libmain.a:l0_floor_store.*(.literal .text .literal.* .text.*)
  } > iram_loader_seg
}
