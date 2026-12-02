/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

/*
 * ESP32-C3 bootloader: rtc_clk.c's code first in iram_loader_seg.
 *
 * rtc_clk_init (rtc_clk_init.c, not named by IDF's bootloader.ld, so in
 * iram_seg) ends in a compressed tail jump (c.j, +-2 KiB) to
 * rtc_clk_apb_freq_update, an IRAM_ATTR function of rtc_clk.c that
 * bootloader.ld's stray-IRAM catch, *(.iram1 .iram1.*), puts in
 * .iram_loader.text behind every other object's .iram1. Once layer 0 grew
 * (#1318), the jump no longer reached (R_RISCV_RVC_JUMP truncated).
 * iram_seg ends where iram_loader_seg begins, so placing rtc_clk.c at the
 * start of iram_loader_seg puts its target right after the end of iram_seg,
 * within reach of rtc_clk_init whatever else grows in front of it.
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
    *libesp_hw_support.a:rtc_clk.*(.iram1 .iram1.* .literal .text .literal.* .text.*)
  } > iram_loader_seg
}
INSERT BEFORE .iram_loader.text;
