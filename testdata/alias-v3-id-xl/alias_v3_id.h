/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * The unit tests' stand-in for an image whose 120-character software version
 * takes the version-3 claims set past 255 bytes (291 under "fw", 336 under
 * "fw" and "app"): every head around it, its own OCTET STRING's too, in the
 * 82 form (scripts/ref_coswid.py der_forms, tag name tfw:test:past-255).
 */
#define TFW_ALIAS_V3_TAG_ID 0xFF,0x0A,0x39,0xF6,0xD5,0xB3,0x55,0x44,0x81,0xF3,0x12,0xC4,0x9E,0xDF,0xA1,0x23
#define TFW_ALIAS_V3_SW_VERSION "0.5.1-rc.1+build.20261217.xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"
