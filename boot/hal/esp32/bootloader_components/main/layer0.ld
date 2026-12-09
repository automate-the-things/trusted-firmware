/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

/*
 * ESP32-C3 bootloader: esp_log_timestamp and rtc_clk.c's IRAM_ATTR functions
 * last in iram_loader_seg, where every caller's call to them reaches however
 * layer 0 grows.
 *
 * Code in iram_seg calls into iram_loader_seg: rtc_clk_init (rtc_clk_init.c,
 * which IDF's bootloader.ld does not name) tail-calls rtc_clk_apb_freq_update,
 * an IRAM_ATTR function of rtc_clk.c, and calls esp_log_timestamp (an alias of
 * esp_log_early_timestamp, liblog.a, in .text.esp_log_early_timestamp), and
 * every early log line of bootloader_support's iram_seg objects calls
 * esp_log_timestamp too (bootloader_init_spi_flash's print_flash_info,
 * bootloader_read_bootloader_header). ld relaxes such a call to a compressed
 * jump (c.j/c.jal, +-2 KiB) while its target is in reach, then shrinks the code
 * in front of the caller, which moves the caller down and away from
 * iram_loader_seg, whose start is fixed: the jump no longer reaches
 * (R_RISCV_RVC_JUMP truncated). rtc_clk_apb_freq_update broke at #1318 and
 * esp_log_timestamp at #1373, both once the callee sat at the start of
 * iram_loader_seg; the fix for those, the callees first in iram_loader_seg,
 * then put them in reach of every caller near the end of iram_seg, and
 * bootloader_init_spi_flash and bootloader_read_bootloader_header broke next.
 *
 * So the callees go last in iram_loader_seg, after IDF's .iram_loader.text.
 * From iram_seg they are then the whole of iram_loader_seg's code away, far
 * beyond 2 KiB, so ld keeps every call from iram_seg at a 4-byte jal (+-1 MiB),
 * which reaches whatever ld later shrinks. A caller in iram_loader_seg sits
 * below them, so shrinking only brings it closer. Neither holds by placement
 * luck: no growth of layer 0 or of IDF's code can put a compressed jump to them
 * out of reach. They stay in iram_loader_seg, which the app never loads over
 * (its memory map ends at bootloader_iram_loader_seg_start, bootloader.ld's
 * ASSERT): the loader's own log lines call esp_log_timestamp while it copies
 * the app over iram_seg. Only these sections move, within iram_loader_seg (the
 * region's size is unchanged): the rest of liblog.a and rtc_clk.c stays where
 * bootloader.ld puts it. Any further callee of iram_seg code that bootloader.ld
 * puts in iram_loader_seg belongs here as well.
 *
 * ld reads this script before bootloader.ld (CMakeLists.txt), so its section
 * statement is the first to match those input sections: ld maps input sections
 * to output sections before it acts on INSERT, so .iram_loader.text's
 * *liblog.a:(.text.*) does not take them. INSERT AFTER .iram_loader.text then
 * lays the section out behind IDF's, in the same region. Its start is aligned:
 * it becomes a segment of its own in the bootloader image, and the ROM refuses
 * an image (secure boot: "Invalid image block") whose segment loads at an
 * address that is not word-aligned, which .iram_loader.text's end need not be.
 * bootloader.ld, a -T script read after this one, is still the link's script:
 * no default script comes in.
 *
 * iram_loader_seg is declared once, by bootloader.ld's MEMORY, and this script
 * never names it as a region: read first, a "> iram_loader_seg" here made ld
 * create the region undeclared ("not declared"), and bootloader.ld's MEMORY
 * then redeclared it (DS-11412). So the section takes an address instead, the
 * end of .iram_loader.text rounded up to 16 bytes, which is where the region
 * would have put it, and its LMA is that address. Should IDF ever place a
 * section after .iram_loader.text in the region, ld's own section-overlap
 * check refuses the link rather than lay the two on top of each other. The
 * ASSERT keeps the bound "> iram_loader_seg" kept: ORIGIN and LENGTH are
 * evaluated once every script is read, so they name bootloader.ld's
 * declaration and declare nothing.
 */
SECTIONS
{
  .iram_loader.text.rtc_clk ALIGN (ADDR (.iram_loader.text) + SIZEOF (.iram_loader.text), 16) : ALIGN (16)
  {
    *(.literal.esp_log_early_timestamp .text.esp_log_early_timestamp)
    *libesp_hw_support.a:rtc_clk.*(.iram1 .iram1.*)
  }
  ASSERT (ADDR (.iram_loader.text.rtc_clk) + SIZEOF (.iram_loader.text.rtc_clk)
          <= ORIGIN (iram_loader_seg) + LENGTH (iram_loader_seg),
          "layer0.ld: .iram_loader.text.rtc_clk overflows iram_loader_seg")
}
INSERT AFTER .iram_loader.text;

/*
 * Layer 0's own code (libmain.a, this component) last in iram_seg, behind
 * IDF's .iram.text. In front of it, IDF's iram_seg code (bootloader_init,
 * bootloader_init_spi_flash, bootloader_check_bootloader_validity, rtc_clk_init
 * and the rest) moved down by every byte that layer 0's relaxed calls saved,
 * so a call of theirs that ld had compressed toward the start of
 * iram_loader_seg (bootloader_read_flash_id, bootloader_execute_flash_command,
 * efuse_hal_chip_revision: the .iram1 code bootloader.ld puts first there) fell
 * out of reach whenever layer 0 changed size. Behind it, IDF's code sits where
 * only IDF's code puts it, and all of layer 0 lies between it and
 * iram_loader_seg, far beyond 2 KiB: those calls stay 4-byte jals however
 * layer 0 grows or shrinks. Layer 0's own calls into iram_loader_seg's start
 * are the ones left in c.j reach, and its callees there are named above.
 *
 * libgcc's __riscv_save_N/__riscv_restore_N, which layer 0's prologues call
 * and its epilogues tail-jump to (-msave-restore, CMakeLists.txt), go behind
 * layer 0 in the same section: every caller sits below them, so shrinking only
 * brings it closer, and they use iram_seg's room, not iram_loader_seg's. Layer
 * 0 is then iram_seg's last code, so the 16 bytes past it that IDF keeps for
 * the CPU's instruction prefetch (bootloader.ld's ". += 16") are kept here.
 *
 * bootloader.ld has two .iram.text statements, the entry's (.entry.text,
 * .init) and IDF's code, and INSERT AFTER .iram.text would take the first:
 * INSERT BEFORE .riscv.attributes, the statement after the second, lays the
 * section out behind IDF's code. Its start is aligned as the section above is:
 * it is a segment of the image.
 *
 * As above, the section names no region (iram_seg is bootloader.ld's alone,
 * DS-11412) and takes an address: the location counter, which after IDF's
 * second .iram.text statement is that section's end, rounded up to 16 bytes,
 * where "> iram_seg" put it. ADDR (.iram.text) cannot name that end: ld keeps
 * the two .iram.text statements as two sections and ADDR takes the first, the
 * entry's. The ASSERTs keep the bound "> iram_seg" kept, start and end.
 */
SECTIONS
{
  .iram.text.l0 ALIGN (16) : ALIGN (16)
  {
    *libmain.a:(.literal .text .literal.* .text.*)
    *libgcc.a:save-restore.*(.literal .text .literal.* .text.*)
    . += 16;
  }
  ASSERT (ADDR (.iram.text.l0) >= ORIGIN (iram_seg),
          "layer0.ld: .iram.text.l0 starts outside iram_seg")
  ASSERT (ADDR (.iram.text.l0) + SIZEOF (.iram.text.l0)
          <= ORIGIN (iram_seg) + LENGTH (iram_seg),
          "layer0.ld: .iram.text.l0 overflows iram_seg")
}
INSERT BEFORE .riscv.attributes;
