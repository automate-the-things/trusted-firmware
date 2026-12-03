/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

/*
 * ESP32-C3 bootloader: rtc_clk_init's two callees in iram_loader_seg,
 * esp_log_timestamp and rtc_clk.c's IRAM_ATTR functions, first in
 * iram_loader_seg.
 *
 * rtc_clk_init (rtc_clk_init.c, which IDF's bootloader.ld does not name, so in
 * iram_seg) calls into iram_loader_seg twice: it tail-calls
 * rtc_clk_apb_freq_update, an IRAM_ATTR function of rtc_clk.c that
 * bootloader.ld's stray-IRAM catch, *(.iram1 .iram1.*), puts in
 * .iram_loader.text behind every other object's .iram1, and it calls
 * esp_log_timestamp (an alias of esp_log_early_timestamp, liblog.a, in
 * .text.esp_log_early_timestamp), which bootloader.ld puts in
 * .iram_loader.text behind all of that .iram1. ld relaxes each call to a
 * compressed jump (c.j/c.jal, +-2 KiB) while it is in reach, then shrinks the
 * code in front of rtc_clk_init, which moves the caller away from
 * iram_loader_seg. Once layer 0 grew, the jumps no longer reached
 * (R_RISCV_RVC_JUMP truncated): rtc_clk_apb_freq_update at #1318,
 * esp_log_timestamp at #1373. iram_seg ends where iram_loader_seg begins, so
 * both callees at the start of iram_loader_seg sit right after the end of
 * iram_seg, within reach of rtc_clk_init. esp_log_early_timestamp, a few
 * instructions, goes first so that it adds next to nothing to
 * rtc_clk_apb_freq_update's distance. Only these sections move, within
 * iram_loader_seg (the region's size is unchanged): the rest of liblog.a and
 * rtc_clk.c stays where bootloader.ld puts it, so no other call into them gets
 * longer. Any further callee of rtc_clk_init that bootloader.ld puts in
 * iram_loader_seg belongs here as well.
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
    *(.literal.esp_log_early_timestamp .text.esp_log_early_timestamp)
    *libesp_hw_support.a:rtc_clk.*(.iram1 .iram1.*)
  } > iram_loader_seg
}
