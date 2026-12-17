/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * The unit tests' stand-in for the header the firmware build writes
 * (scripts/ref_coswid.py --id-header, mk/firmware.mk): the tag-id and software
 * version of testdata/uccs_vectors.h's TFWV_UCCS_V3_TAG_ID and
 * TFWV_UCCS_V3_SWVER, which the pinned certificates carry.
 */
#define TFW_ALIAS_V3_TAG_ID 0x6F,0x9C,0x2B,0x1E,0x3D,0x4A,0x4C,0x5B,0x8E,0x7F,0x0A,0x1B,0x2C,0x3D,0x4E,0x5F
#define TFW_ALIAS_V3_SW_VERSION "0.5.1"
/* The DER length form, 1 (81 n) or 2 (82 n n), of each head around the
 * claims set, per layer set (alias_tmpl_v3.h FW, alias_tmpl_v3_app.h APP). */
#define TFW_ALIAS_V3_FW_F_CLAIMS 1
#define TFW_ALIAS_V3_FW_F_UCCS 1
#define TFW_ALIAS_V3_FW_F_EVID_OCT 1
#define TFW_ALIAS_V3_FW_F_EVID_EXT 1
#define TFW_ALIAS_V3_FW_F_EXTS_SEQ 1
#define TFW_ALIAS_V3_FW_F_EXTS_TAG 1
#define TFW_ALIAS_V3_APP_F_CLAIMS 1
#define TFW_ALIAS_V3_APP_F_UCCS 1
#define TFW_ALIAS_V3_APP_F_EVID_OCT 1
#define TFW_ALIAS_V3_APP_F_EVID_EXT 1
#define TFW_ALIAS_V3_APP_F_EXTS_SEQ 2
#define TFW_ALIAS_V3_APP_F_EXTS_TAG 2
