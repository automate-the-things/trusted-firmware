/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

/*
 * ESP32-C3 bootloader: rtc_clk.c's IRAM_ATTR functions first in
 * iram_loader_seg.
 *
 * rtc_clk_init (rtc_clk_init.c, which IDF's bootloader.ld does not name, so in
 * iram_seg) tail-calls rtc_clk_apb_freq_update, an IRAM_ATTR function of
 * rtc_clk.c that bootloader.ld's stray-IRAM catch, *(.iram1 .iram1.*), puts in
 * .iram_loader.text behind every other object's .iram1. ld relaxes the call to
 * a compressed jump (c.j, +-2 KiB) while it is in reach, then shrinks the code
 * in front of rtc_clk_init, which moves the caller away from iram_loader_seg.
 * Once layer 0 grew (#1318), the jump no longer reached (R_RISCV_RVC_JUMP
 * truncated). iram_seg ends where iram_loader_seg begins, so rtc_clk.c's
 * .iram1 at the start of iram_loader_seg sits right after the end of
 * iram_seg, within reach of rtc_clk_init. Only the .iram1 sections move: the
 * rest of rtc_clk.c stays where bootloader.ld puts it, so no other call into
 * rtc_clk.c gets longer.
 *
 * ld reads this script before bootloader.ld (CMakeLists.txt), so this is the
 * first output section in the link and the first to match those input
 * sections, and it takes the start of iram_loader_seg, with IDF's
 * .iram_loader.text after it. (INSERT BEFORE .iram_loader.text cannot do it:
 * ld inserts after the section before it, and there is none.) The region is
 * declared by bootloader.ld, read after: ld warns that it is not yet declared,
 * then that bootloader.ld redeclares it, and the declaration applies to it.
 *
 * The section lies in iram_loader_seg ahead of _loader_text_start: the app
 * never loads there, as its memory map ends at bootloader_iram_loader_seg_start
 * (bootloader.ld's ASSERT on it).
 */
SECTIONS
{
  .iram_loader.text.rtc_clk :
  {
    . = ALIGN (16);
    *libesp_hw_support.a:rtc_clk.*(.iram1 .iram1.*)
  } > iram_loader_seg
}
