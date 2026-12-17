/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * The unit tests' stand-in for the header the firmware build writes
 * (scripts/ref_coswid.py --id-header, mk/firmware.mk): the tag-id and software
 * version of testdata/uccs_vectors.h's TFWV_UCCS_V3_TAG_ID and
 * TFWV_UCCS_V3_SWVER, which the pinned certificates carry.
 */
#define TFW_ALIAS_V3_TAG_ID 0x6F,0x9C,0x2B,0x1E,0x3D,0x4A,0x4C,0x5B,0x8E,0x7F,0x0A,0x1B,0x2C,0x3D,0x4E,0x5F
#define TFW_ALIAS_V3_SW_VERSION "0.5.1"
