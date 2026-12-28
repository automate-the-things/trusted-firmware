/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * NXP FRDM-IMX95-PRO, the i.MX 95's Cortex-M7 (SPEC row `imx95`): a board of
 * the generic Cortex-M port. The board is NXP UM12527 ("FRDM-IMX95-PRO Board
 * User Manual", Rev. 1.0), the SoC NXP IMX95RM ("i.MX 95 Applications
 * Processor Reference Manual"), which this project does not hold: a SoC fact
 * here or in src/hal/cortex-m/imx95/ with no citation where it is stated is
 * TO CONFIRM against it (docs/plans/1440.md slice 9 lists them). The board
 * read (docs/imx95/engineering.md section 9.4.1) confirmed the GPIO1 to
 * GPIO5 and TPM bases; the SCMI channel below cites its sources.
 *
 * The byte link is LPUART7, the M7 console on port 2 of the board, on
 * GPIO_IO36/37 at ALT2 (owner ruling 1243, #474; PR #449 bench record
 * section 14). The pins are four RGPIO
 * lines, GPIO2_IO00 to GPIO2_IO03 (board.c): two GPIO pins and the two that
 * carry the TPM's PWM channels. Pulse timing and attestation (the soft root)
 * are on; analog, PWM, tone and I2C only in their profile.mk rows; every other
 * capability is off by file selection. The System
 * Manager owns the pin mux (IOMUXC) and assigns pins and peripherals to the
 * M7, so the HAL muxes nothing: a pin the configuration did not give the M7
 * does not move.
 *
 * The board id is 0x41 (docs/boards/board-id-registry.md).
 */
#ifndef TFW_BOARD_FRDM_IMX95_M7_H
#define TFW_BOARD_FRDM_IMX95_M7_H

#define TFW_BOARD_NAME "frdm-imx95-m7"
#define TFW_BOARD_ID   0x41u   /* confirmed, owner ruling 1881 TF-1 */
#define TFW_HWMODEL_BOARD 0x0007u  /* go-xkms EAT profile section 3: hwmodel's board number */

/* No tfw-boot (AHAB alone, docs/plans/1440.md slice 8): OTA_ACTIVATE's manifest
 * check runs the M7's own install-time gate on the kept staged trailer
 * (src/core/ota_gate_imx95.c, slice 11; include/tfw/config.h). */
#define TFW_OTA_INSTALL_GATE(p, raw, tr, digest, len, env, env_len) \
    tfw_imx95_ota_gate((p), (raw), (digest), (len), (env), (env_len))
#define TFW_OTA_GATE_TRAILER_LEN 128u

/* UUIDv5(TFW_SUIT_VENDOR_ID, "frdm-imx95-m7"): the SUIT class id a manifest
 * for this board names, so the M7's install-time gate (#1440 slice 11) binds.
 * 1f552c3e-d5c1-5c82-a908-e8c3912522d9. */
#define TFW_SUIT_CLASS_ID { 0x1fu, 0x55u, 0x2cu, 0x3eu, 0xd5u, 0xc1u, 0x5cu, 0x82u, \
                            0xa9u, 0x08u, 0xe8u, 0xc3u, 0x91u, 0x25u, 0x22u, 0xd9u }

/* The policy-set and script class ids, UUIDv5(TFW_SUIT_VENDOR_ID,
 * "frdm-imx95-m7/policy") and (..., "frdm-imx95-m7/script")
 * (docs/hsm-self-defence/adr-response-policy-format.md D2): the image links
 * the tamper-response engine in the soft:HSM=1 row (profile.mk HSM).
 * 99dd3c21-d78d-579c-b2c0-2a55af31ac48, afa1411b-43a7-543a-9339-6a36a8ceff4c. */
#define TFW_SUIT_POLICY_CLASS_ID { 0x99u, 0xddu, 0x3cu, 0x21u, 0xd7u, 0x8du, 0x57u, 0x9cu, \
                                   0xb2u, 0xc0u, 0x2au, 0x55u, 0xafu, 0x31u, 0xacu, 0x48u }
#define TFW_SUIT_SCRIPT_CLASS_ID { 0xafu, 0xa1u, 0x41u, 0x1bu, 0x43u, 0xa7u, 0x54u, 0x3au, \
                                   0x93u, 0x39u, 0x6au, 0x36u, 0xa8u, 0xceu, 0xffu, 0x4cu }

/* The SAR ADC is built only in the soft:ADC=1 row (profile.mk): -DTFW_CM_ADC=1
 * appends the analog pins after the two GPIO pins and names the channels. */
#ifndef TFW_CM_ADC
#define TFW_CM_ADC 0
#endif

/* The two GPIO pins that carry the TPM's PWM channels (board.c), after
 * every pin above, so they add to TFW_PIN_COUNT by their own term. */
#define TFW_GPIO_PWM_PINS 2u

#if TFW_CM_ADC
#define TFW_PIN_COUNT  (4u + TFW_GPIO_PWM_PINS)
#else
#define TFW_PIN_COUNT  (2u + TFW_GPIO_PWM_PINS)
#endif
#define TFW_PORT_COUNT 5u      /* GPIO1 to GPIO5 */
#ifdef TFW_CM_PWM
#define TFW_PWM_COUNT  2u
#else
#define TFW_PWM_COUNT  0u
#endif
#if TFW_CM_ADC
#define TFW_ADC_COUNT  2u      /* channels 0 and 1, the analog pins' */
#else
#define TFW_ADC_COUNT  0u
#endif
#define TFW_EEPROM_SIZE 0u

#if TFW_CM_ADC
#define TFW_FEATURE_ANALOG  1
#else
#define TFW_FEATURE_ANALOG  0
#endif
#ifdef TFW_CM_PWM
#define TFW_FEATURE_PWM     1
#else
#define TFW_FEATURE_PWM     0
#endif
/* Tone on a GPT compare interrupt toggling pin 1 (src/hal/cortex-m/imx95/
 * hal_tone.c), off by default: the timer's base is TO CONFIRM (docs/imx95/
 * architecture.md question 17) and the soft:TONE=1 row builds it. */
#if defined(TFW_CM_TONE)
#define TFW_FEATURE_TONE    1
#define TFW_TONE_PIN        1u   /* GPIO2_IO01 */
#else
#define TFW_FEATURE_TONE    0
#endif
/* PULSE_IN and PULSE_CAPTURE: src/hal/cortex-m/hal_pulse.c, counting SysTick
 * on the processor clock (TFW_CM_CPU_HZ below) across its reloads. */
#define TFW_FEATURE_PULSE   1
#define TFW_FEATURE_EEPROM  0
/* I2C over one LPI2C instance (src/hal/cortex-m/imx95/hal_bus.c), on only in
 * the soft:I2C=1 row (profile.mk): built and host-tested, not run on the
 * board, and the instance's base below is zero until it is known. */
#if defined(TFW_CM_I2C)
#define TFW_FEATURE_I2C     1
#else
#define TFW_FEATURE_I2C     0
#endif
#define TFW_FEATURE_SPI     0
#define TFW_FEATURE_ONEWIRE 0

/* The soft root, as on mps2-an505, or the EdgeLock enclave (CRYPTO=ele). This
 * board has no tfw-boot, so no UDS or CDI is supplied. */
#define TFW_FEATURE_ATTEST 1
/* No alias certificate and no CSR on either tier. The builder names the
 * tier's public key, and the enclave provider has none to give: with
 * TFW_IMX95_ELE_MU_BASE zero its init refuses. mk/firmware.mk reads these
 * lines and links neither command. The #ifndef is for the host tests, which
 * build on this header with the certificate on. */
#ifndef TFW_FEATURE_ALIAS_CERT
#define TFW_FEATURE_ALIAS_CERT 0
#endif
#define TFW_FEATURE_ATTEST_CSR 0

/* The M7's core clock, which SysTick counts. The System Manager configuration
 * sets it; 800 MHz is the part's M7 maximum (NXP IMX95CEC, the i.MX 95 data
 * sheet; TO CONFIRM against the configuration trusted-imx95 ships). */
#define TFW_CM_CPU_HZ 800000000uL

/* LPUART7's functional clock root, the 24 MHz oscillator (TO CONFIRM: the
 * System Manager configuration sets the root). The baud divisor counts it. */
#define TFW_IMX95_LPUART_CLK_HZ 24000000uL

/* The LPI2C instance the M7's I2C uses (src/hal/cortex-m/imx95/hal_bus.c).
 * Which one the System Manager gives the M7, and on which pins, is open
 * (docs/imx95/architecture.md questions 13 and 17), so the base is zero:
 * unsupported, every I2C call answers TFW_ERR_UNSUPPORTED and touches no
 * register. Its functional clock root, which the divisor counts, is the 24 MHz
 * oscillator as the LPUART's (TO CONFIRM: the configuration sets the root). */
#define TFW_IMX95_LPI2C_BASE    0x00000000uL
#define TFW_IMX95_LPI2C_CLK_HZ  24000000uL

/* The M7's TPM for PWM (src/hal/cortex-m/imx95/hal_pwm.c, tpm.h). The low-
 * power domain has two, tpm1 and tpm2 (Linux imx95.dtsi; tpm.h lists every
 * base, each confirmed by the board read, docs/imx95/engineering.md
 * section 9.4.1), and which one the System Manager gives the M7 is open
 * (docs/imx95/architecture.md question 17): zero, unsupported, until it
 * is known; every PWM call answers TFW_ERR_UNSUPPORTED and touches no
 * register. Its clock root, the 24 MHz oscillator as LPUART7's, is TO
 * CONFIRM: the System Manager configuration sets it. No image overrides the
 * base; mk/host.mk's test_board_frdm-imx95-m7_pwm_base passes a stand-in one
 * so the board's PWM pin mapping is checked as it will be once it is known. */
#ifndef TFW_IMX95_TPM_BASE
#define TFW_IMX95_TPM_BASE    0x00000000uL
#endif

/* Handing a PWM pad between the TPM and RGPIO. src/caps/pwm.c's duty 0 stops
 * the channel so that a later DIGITAL_WRITE drives the pin, which needs the
 * pad muxed back from its TPM channel to RGPIO; the System Manager owns the
 * pads' mux, and the M7's way to ask it (SCMI pin control) is used for the
 * console pads only. Until it covers the PWM pads, this is 0: no pin offers a
 * PWM channel even with the TPM known, and hal_pwm.c refuses every PWM call,
 * so the pad never leaves RGPIO. Only the board's descriptor test sets it, to
 * check the pin mapping it will have. */
#ifndef TFW_IMX95_PWM_PAD_HANDOFF
#define TFW_IMX95_PWM_PAD_HANDOFF 0
#endif

/* The board's PWM pins carry their channels only with both known. */
#define TFW_IMX95_PWM_LIVE (TFW_IMX95_TPM_BASE != 0u && TFW_IMX95_PWM_PAD_HANDOFF)
#define TFW_IMX95_TPM_CLK_HZ  24000000uL

/* Flash geometry, as addresses in the M7's ITCM. TFW_FLASH_TOTAL is the
 * ITCM's end (include/tfw/boot.h asserts the application region fits below
 * it). AHAB alone (#1440 slice 8): the System Manager starts the boot
 * container's M7 image from ITCM 0, so the application region is at the
 * ITCM's base, the code budget FLASH_BUDGET long, and no tfw-boot region is
 * reserved (size 0, as on the ESP32 boards, whose loader is outside the
 * slots). */
#define TFW_BOOT_REGION_SIZE  0uL   /* AHAB in the boot container, no tfw-boot */
#define TFW_APP_REGION_BASE   0x00000000uL
#define TFW_APP_REGION_SIZE   0x00030000uL   /* 192 KiB, FLASH_BUDGET */
#define TFW_FLASH_TOTAL       0x00040000uL   /* 256 KiB of ITCM */

/* The platform block, the 192 bytes the AVR keeps in EEPROM
 * (include/tfw/boot.h): the last 4 KiB of the ITCM. TCM: it survives a reset
 * and a reload, not a power cycle. */
#define TFW_CM_PLATFORM_BASE  0x0003F000uL
#define TFW_CM_PLATFORM_SIZE  0x00001000uL

/* The M7 agent's SCMI channel to the System Manager and the domains the
 * tamper-response engine's A1 and A2 switch through it (src/hal/cortex-m/imx95/
 * hsm_port.c; docs/hsm-self-defence/engineering.md, slice 5). Every
 * value is the System Manager configuration's.
 *
 * Sources (all public NXP):
 * - imx-sm configs/mx95evk.cfg, LM1 "M7": SCMI_AGENT0 on "MAILBOX type=mu,
 *   mu=9", a2p channel "db=0, xport=smt, check=crc32"; LM1 owns MU5_A.
 * - imx-sm devices/MIMX95/include/MIMX95_MU.h, MU_BASE_PTRS: SM index 9 is
 *   AON__MUI_A5__MUB (the SM's side), index 8 its MUA (ours); the same table
 *   puts the A55's channel (mu=3) on MUI_A2, 0x445B0000, which is Linux
 *   imx95.dtsi's scmi mailbox, so the index mapping holds.
 * - mcux-sdk devices/MIMX9596/MIMX9596_cm7.h: MU5_MUA_BASE 0x44610000.
 * - The SMT area is the MU's own SRAM at base + 0x1000, 0x80 bytes per
 *   doorbell (imx-sm mb_mu; Linux imx95.dtsi sram@445b1000, scmi-sram-section
 *   0x80): doorbell 0 is the first 0x80 bytes.
 * - IMX95RM Rev. 7, section 3.5 Table 16 p. 101, section 55.1.1 p. 2746,
 *   section 55.3.3 p. 2749 and section 55.7.1.1 p. 2757: MU5_MUA is at
 *   0x44610000 and is the M7's side, with the M33 (the SM) on side B; each
 *   MU's SRAM is 1 KB at base + 0x1000.
 * Every SMT message carries a CRC32 (check=crc32).
 * The agent's own ids are set below. The tamper-response engine's
 * (TFW_IMX95_HSM_*) stay OPEN (for the PHYs' domain, hsm-self-defence
 * architecture Q10), and there zero means unsupported: an action whose id is
 * zero, or any action while the channel is zero, answers TFW_ERR_UNSUPPORTED
 * and sends nothing. */
#define TFW_IMX95_SCMI_MU_BASE   0x44610000uL   /* MU5_MUA, M7 side of SM mu=9 */
#define TFW_IMX95_SCMI_SHM_BASE  0x44611000uL   /* MU5 SRAM, doorbell 0's area */
#define TFW_IMX95_SCMI_SHM_LEN   0x80u          /* one SMT channel */
#define TFW_IMX95_SCMI_DOORBELL  0u             /* the MU GCR bit, db=0 */
/* The same MAILBOX line's check=crc32: each message's CRC-32 at shm+0x0C,
 * both ways (scmi_mu.h, tfw_scmi_crc32). */
#define TFW_IMX95_SCMI_CRC       1u

/* What the System Manager lets the M7's agent ask for. Source: trusted-imx95,
 * system-manager/m7-scmi.txt at 0eb77123bc338cc0fea717b488ec5b45400c9f59, the
 * SCMI permissions of agent 0, the Cortex-M7, in the configuration
 * mx95frdm-pro. The M7 asks only for what that file lists. It lists no reset
 * domain, so there is no reset id here. Agent 0 is an index, not "none". */
#define TFW_IMX95_SCMI_AGENT         0u
#define TFW_IMX95_SCMI_LPUART7_CLOCK 146u  /* DEV_SM_CLK_LPUART7: the console's clock */
/* The logical machine the agent may act on ("lmm 2"). Not the M7's own number:
 * the A55's device tree and Linux give that as 1 (docs/imx95/engineering.md,
 * section 9.4.1). */
#define TFW_IMX95_SCMI_LM            2u
#define TFW_IMX95_SCMI_M7_POWER      17u   /* DEV_SM_PD_M7 */

/* LPUART7's pads, which the SM owns: the M7 asks it, over the channel above,
 * to mux them before the console starts (console_pins.c). Port 2 of the
 * FRDM-IMX95-PRO is wired to GPIO_IO36 (TX) and GPIO_IO37 (RX), LPUART7 at
 * ALT2 (owner ruling 1243, #474; PR #449 bench record section 14: the vendor
 * M7 demo's mux; imx-sm devices/MIMX95/drivers/fsl_iomuxc.h at 44f76dcb,
 * lines 328 and 331, IOMUXC_PAD_GPIO_IO36__LPUART7_TX and
 * IOMUXC_PAD_GPIO_IO37__LPUART7_RX). The SM's pin ids are 40 and 41: the id
 * is the mux register's index from 0x443C0000 (0xA0 / 4 and 0xA4 / 4).
 * The pad configuration is 0: the mux alone, the pads keep the SM's setting.
 * RX's input select is not sent: its reset value, 0, selects GPIO_IO37
 * (section 14 read it so). */
#define TFW_IMX95_CONSOLE_TX_PAD  40u   /* GPIO_IO36 */
#define TFW_IMX95_CONSOLE_RX_PAD  41u   /* GPIO_IO37 */
#define TFW_IMX95_CONSOLE_PAD_MUX 2u    /* ALT2 */
#define TFW_IMX95_CONSOLE_PAD_CFG 0u    /* mux only */

/* The SAR ADC instance the System Manager gives the M7 (src/hal/cortex-m/
 * imx95/sar_adc.h), open as design questions 13 and 17 are. TO CONFIRM
 * against IMX95RM and the pinned MIMX9596_cm7.h or imx95.dtsi
 * (docs/reference/README.md); no pinned source is held yet, so it stays zero,
 * which means unsupported: init succeeds, every read answers
 * TFW_ERR_UNSUPPORTED, and no register is touched. */
#ifndef TFW_IMX95_ADC_BASE
#define TFW_IMX95_ADC_BASE       0x00000000uL   /* the SAR ADC's base */
#endif
#ifndef TFW_IMX95_HSM_PHY_RESET
#define TFW_IMX95_HSM_PHY_RESET  0u             /* A1: the PHYs' reset domain */
#endif
#ifndef TFW_IMX95_HSM_PHY_POWER
#define TFW_IMX95_HSM_PHY_POWER  0u             /* A1: the PHYs' power domain */
#endif
#ifndef TFW_IMX95_HSM_A55_POWER
#define TFW_IMX95_HSM_A55_POWER  0u             /* A2: the A55's power domain */
#endif
#ifndef TFW_IMX95_HSM_A55_LM
#define TFW_IMX95_HSM_A55_LM     0u             /* A2: the A55's logical machine (imx-sm LMM) */
#endif
/* A5 names no domain: SYSTEM_POWER_STATE_SET (DEN0056E section 4.4.2.5, in
 * scmi.c) acts on the whole system. What is open is whether the M7's agent may
 * send it (hsm-self-defence architecture question 7); 1 once it may. */
#ifndef TFW_IMX95_HSM_SHUTDOWN
#define TFW_IMX95_HSM_SHUTDOWN   0u
#endif

/* The enclave's side of the engine, S3 and A4 (hsm_port.c; hsm-self-defence
 * engineering.md slice 6). Every value here is a PLACEHOLDER: no document
 * this project holds gives it, and none is invented. Zero means unsupported,
 * as above: while the MU is zero, S3 measures nothing and raises nothing and
 * A4 answers TFW_ERR_UNSUPPORTED, so the engine locks down (R3) having wiped
 * nothing; while the delete's id or every key id is zero, A4 does the same.
 *
 * The M7's MU to the enclave, and its interrupt index in SESSION_OPEN: OPEN,
 * docs/imx95/architecture.md question 3. */
#ifndef TFW_IMX95_ELE_MU_BASE
#define TFW_IMX95_ELE_MU_BASE    0x00000000uL
#endif
#ifndef TFW_IMX95_ELE_MU_IRQ
#define TFW_IMX95_ELE_MU_IRQ     0u
#endif
/* The key store A4 opens and the keys it deletes are go-xkms's (architecture
 * H18, question 19), and the enclave binds a store to the domain and MU that
 * created it (question 4), so the M7 may be refused it. A4 here is
 * unsupported until go-xkms defines the seam (the owner's answer to #50 plan
 * question 5, ruling 1873, item 459), and the key-group delete waits on an
 * NXP source for its request (RM00284 does not give it, A Q5). */
#ifndef TFW_IMX95_HSM_KEY_STORE
#define TFW_IMX95_HSM_KEY_STORE  0u             /* the store's id */
#endif
#ifndef TFW_IMX95_HSM_KEY_NONCE
#define TFW_IMX95_HSM_KEY_NONCE  0u             /* its nonce */
#endif
#ifndef TFW_IMX95_HSM_WIPE_KEYS
#define TFW_IMX95_HSM_WIPE_KEYS  0u             /* the key ids, at most four */
#endif
/* The delete-key message (ele_mu.h struct tfw_ele_del_layout): RM00284 gives
 * the call and its strict flag, not the message's id or words. */
#ifndef TFW_IMX95_ELE_DEL_CMD
#define TFW_IMX95_ELE_DEL_CMD          0u       /* the message id */
#endif
#ifndef TFW_IMX95_ELE_DEL_CMD_WORDS
#define TFW_IMX95_ELE_DEL_CMD_WORDS    0u       /* request words, header counted */
#endif
#ifndef TFW_IMX95_ELE_DEL_RSP_WORDS
#define TFW_IMX95_ELE_DEL_RSP_WORDS    0u       /* response words */
#endif
#ifndef TFW_IMX95_ELE_DEL_W_HANDLE
#define TFW_IMX95_ELE_DEL_W_HANDLE     0u       /* the key management handle's word */
#endif
#ifndef TFW_IMX95_ELE_DEL_W_KEY
#define TFW_IMX95_ELE_DEL_W_KEY        0u       /* the key id's word */
#endif
#ifndef TFW_IMX95_ELE_DEL_W_FLAGS
#define TFW_IMX95_ELE_DEL_W_FLAGS      0u       /* the flags' word */
#endif
#ifndef TFW_IMX95_ELE_DEL_FLAGS_SHIFT
#define TFW_IMX95_ELE_DEL_FLAGS_SHIFT  0u       /* the flags' bit offset in it */
#endif
/* S3's expected-value keys in the policy set (adr-response-policy-format.md
 * question 9), one per field the attestation reports; 0 is no key, and an
 * expected value under a key the port does not know is a mismatch. */
#define TFW_IMX95_S3_KEY_LMDA        0u         /* the lifecycle */
#define TFW_IMX95_S3_KEY_ROM_PATCH   0u         /* the ROM patch hash */
#define TFW_IMX95_S3_KEY_SHA_FW      0u         /* the enclave firmware's hash */
#define TFW_IMX95_S3_KEY_OEM_SRKH    0u         /* the OEM SRK hash */
#define TFW_IMX95_S3_KEY_SRK_REVOKE  0u         /* the committed SRK revocation bits */
/* Where GET_INFO's buffer holds the ROM patch hash and the OEM SRK hash.
 * RM00284 section 3.13 names both fields, but no source this project holds
 * gives their byte offset or length in the response. Length 0: the port
 * cannot read them, so a policy that expects either is a mismatch. */
#ifndef TFW_IMX95_ELE_INFO_ROM_PATCH_OFF
#define TFW_IMX95_ELE_INFO_ROM_PATCH_OFF  0u
#endif
#ifndef TFW_IMX95_ELE_INFO_ROM_PATCH_LEN
#define TFW_IMX95_ELE_INFO_ROM_PATCH_LEN  0u
#endif
#ifndef TFW_IMX95_ELE_INFO_OEM_SRKH_OFF
#define TFW_IMX95_ELE_INFO_OEM_SRKH_OFF   0u
#endif
#ifndef TFW_IMX95_ELE_INFO_OEM_SRKH_LEN
#define TFW_IMX95_ELE_INFO_OEM_SRKH_LEN   0u
#endif
/* Where GET_INFO's buffer holds the SRK revocation bits: length 0, the port
 * cannot read them, so a policy that expects them is a mismatch. */
#ifndef TFW_IMX95_ELE_INFO_SRK_REVOKE_OFF
#define TFW_IMX95_ELE_INFO_SRK_REVOKE_OFF  0u
#endif
#ifndef TFW_IMX95_ELE_INFO_SRK_REVOKE_LEN
#define TFW_IMX95_ELE_INFO_SRK_REVOKE_LEN  0u
#endif
/* The signal intake (#50 slice 10, hsm_intake.h), zero until known: an id of
 * 0 is never matched and nothing is sent to look for it. S1 is the System
 * Manager's notification, its protocol and message ids open (IMX95SRM). */
#ifndef TFW_IMX95_HSM_S1_PROTO
#define TFW_IMX95_HSM_S1_PROTO  0u
#endif
#ifndef TFW_IMX95_HSM_S1_MSG
#define TFW_IMX95_HSM_S1_MSG    0u
#endif
/* S2 is polled with hsm_get_event (architecture question 6 (a), unconfirmed
 * until the slice 10 bench test): its event code, the message's id and words
 * (ele_mu.h struct tfw_ele_event_layout) are open (IMX95RM,
 * imx-secure-enclave). */
#ifndef TFW_IMX95_HSM_S2_EVENT
#define TFW_IMX95_HSM_S2_EVENT         0u
#endif
#ifndef TFW_IMX95_ELE_EVT_CMD
#define TFW_IMX95_ELE_EVT_CMD          0u       /* the message id */
#endif
#ifndef TFW_IMX95_ELE_EVT_CMD_WORDS
#define TFW_IMX95_ELE_EVT_CMD_WORDS    0u       /* request words, header counted */
#endif
#ifndef TFW_IMX95_ELE_EVT_RSP_WORDS
#define TFW_IMX95_ELE_EVT_RSP_WORDS    0u       /* response words */
#endif
#ifndef TFW_IMX95_ELE_EVT_W_SESSION
#define TFW_IMX95_ELE_EVT_W_SESSION    0u       /* the session handle's word */
#endif
#ifndef TFW_IMX95_ELE_EVT_W_COUNT
#define TFW_IMX95_ELE_EVT_W_COUNT      0u       /* the response's event count word */
#endif
#ifndef TFW_IMX95_ELE_EVT_W_FIRST
#define TFW_IMX95_ELE_EVT_W_FIRST      0u       /* the response's first event word */
#endif
/* S5 is an M7 GPIO pin interrupt (question 1 (a)); its pad and the interrupt
 * the System Manager assigns it are open (board schematic, question 11 (c)).
 * IRQ 0 is a real number, so the vector is installed only once ARMED is 1. */
#ifndef TFW_IMX95_HSM_S5_IRQ
#define TFW_IMX95_HSM_S5_IRQ    0u
#endif
#ifndef TFW_IMX95_HSM_S5_ARMED
#define TFW_IMX95_HSM_S5_ARMED  0u
#endif

/* The device attestation message (ele_mu.h struct tfw_ele_attest_layout;
 * engineering.md slice 9): RM00284 section 3.12 gives the call, its nonce and
 * the fields it reports, not the message's id or words, nor the report's
 * size and layout (architecture question 17). While the id is zero S3 asks
 * GET_INFO instead, as above. */
#ifndef TFW_IMX95_ELE_ATT_CMD
#define TFW_IMX95_ELE_ATT_CMD          0u       /* the message id */
#endif
#ifndef TFW_IMX95_ELE_ATT_CMD_WORDS
#define TFW_IMX95_ELE_ATT_CMD_WORDS    0u       /* request words, header counted */
#endif
#ifndef TFW_IMX95_ELE_ATT_RSP_WORDS
#define TFW_IMX95_ELE_ATT_RSP_WORDS    0u       /* response words */
#endif
#ifndef TFW_IMX95_ELE_ATT_W_SESSION
#define TFW_IMX95_ELE_ATT_W_SESSION    0u       /* the session handle's word; 0, none */
#endif
#ifndef TFW_IMX95_ELE_ATT_W_NONCE
#define TFW_IMX95_ELE_ATT_W_NONCE      0u       /* the nonce's first word */
#endif
#ifndef TFW_IMX95_ELE_ATT_W_ADDR_HI
#define TFW_IMX95_ELE_ATT_W_ADDR_HI    0u       /* the report buffer's address, high */
#endif
#ifndef TFW_IMX95_ELE_ATT_W_ADDR_LO
#define TFW_IMX95_ELE_ATT_W_ADDR_LO    0u       /* low */
#endif
#ifndef TFW_IMX95_ELE_ATT_W_SIZE
#define TFW_IMX95_ELE_ATT_W_SIZE       0u       /* the report buffer's size */
#endif
#ifndef TFW_IMX95_ELE_ATT_REPORT_LEN
#define TFW_IMX95_ELE_ATT_REPORT_LEN   0u       /* the report's size in bytes */
#endif
/* Where the report holds each field S3 compares, under the keys above.
 * Length 0: the port cannot read it, so a policy that expects it is a
 * mismatch. */
#ifndef TFW_IMX95_ELE_ATT_LMDA_OFF
#define TFW_IMX95_ELE_ATT_LMDA_OFF        0u
#endif
#ifndef TFW_IMX95_ELE_ATT_LMDA_LEN
#define TFW_IMX95_ELE_ATT_LMDA_LEN        0u
#endif
#ifndef TFW_IMX95_ELE_ATT_ROM_PATCH_OFF
#define TFW_IMX95_ELE_ATT_ROM_PATCH_OFF   0u
#endif
#ifndef TFW_IMX95_ELE_ATT_ROM_PATCH_LEN
#define TFW_IMX95_ELE_ATT_ROM_PATCH_LEN   0u
#endif
#ifndef TFW_IMX95_ELE_ATT_SHA_FW_OFF
#define TFW_IMX95_ELE_ATT_SHA_FW_OFF      0u
#endif
#ifndef TFW_IMX95_ELE_ATT_SHA_FW_LEN
#define TFW_IMX95_ELE_ATT_SHA_FW_LEN      0u
#endif
#ifndef TFW_IMX95_ELE_ATT_OEM_SRKH_OFF
#define TFW_IMX95_ELE_ATT_OEM_SRKH_OFF    0u
#endif
#ifndef TFW_IMX95_ELE_ATT_OEM_SRKH_LEN
#define TFW_IMX95_ELE_ATT_OEM_SRKH_LEN    0u
#endif
#ifndef TFW_IMX95_ELE_ATT_SRK_REVOKE_OFF
#define TFW_IMX95_ELE_ATT_SRK_REVOKE_OFF  0u
#endif
#ifndef TFW_IMX95_ELE_ATT_SRK_REVOKE_LEN
#define TFW_IMX95_ELE_ATT_SRK_REVOKE_LEN  0u
#endif

/* The tenant's public key the M7 checks a policy set or script under
 * (tfw_hsm_port_key, hsm_port.c; tfw_crypto_verify_operator,
 * src/crypto/soft/verify_p256.c), uncompressed P-256 X || Y. ALL ZERO until
 * go-trusted-platform names the key and how it enters the build
 * (adr-response-policy-format.md D3 and question 11; docs/plans/50.md
 * question 2, its recommended answer, which the owner may overrule). The
 * zero point is off the curve, so every load is refused and the default,
 * lockdown, stands. The test vectors' key (testdata/suit_vectors.h
 * SUIT_TENANT_PUB, whose private scalar is public) is never this board's:
 * only the host binary test_imx95_hsm_image_ids passes it by -D (mk/host.mk).
 * Each HSM and ELE id above is under #ifndef for the same reason (#50 slice
 * 9): that binary sets stand-ins; no firmware build overrides any of them. */
#ifndef TFW_IMX95_HSM_TENANT_PUB
#define TFW_IMX95_HSM_TENANT_PUB { \
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, \
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, \
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, \
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u }
#endif

/* Board sizing deviations from config.h: none. */

#endif /* TFW_BOARD_FRDM_IMX95_M7_H */
