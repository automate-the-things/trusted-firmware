/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * The unit tests' stand-in for the layout header the firmware build writes
 * (scripts/ref_coswid.py --layout-header, mk/firmware.mk) for the version in
 * this directory's alias_v3_id.h, with every layer set's forms. */
#define TFW_ALIAS_V3_SW_VERSION_LEN 5u
/* The DER length form, 1 (81 n) or 2 (82 n n), of each head around the
 * claims set, per layer set (alias_tmpl_v3.h FW, alias_tmpl_v3_app.h APP,
 * _HSM with the security-event record, and _S with the secure image's layer). */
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
#define TFW_ALIAS_V3_FW_HSM_F_CLAIMS 1
#define TFW_ALIAS_V3_FW_HSM_F_UCCS 1
#define TFW_ALIAS_V3_FW_HSM_F_EVID_OCT 1
#define TFW_ALIAS_V3_FW_HSM_F_EVID_EXT 1
#define TFW_ALIAS_V3_FW_HSM_F_EXTS_SEQ 2
#define TFW_ALIAS_V3_FW_HSM_F_EXTS_TAG 2
#define TFW_ALIAS_V3_APP_HSM_F_CLAIMS 2
#define TFW_ALIAS_V3_APP_HSM_F_UCCS 2
#define TFW_ALIAS_V3_APP_HSM_F_EVID_OCT 2
#define TFW_ALIAS_V3_APP_HSM_F_EVID_EXT 2
#define TFW_ALIAS_V3_APP_HSM_F_EXTS_SEQ 2
#define TFW_ALIAS_V3_APP_HSM_F_EXTS_TAG 2
#define TFW_ALIAS_V3_FW_S_F_CLAIMS 1
#define TFW_ALIAS_V3_FW_S_F_UCCS 1
#define TFW_ALIAS_V3_FW_S_F_EVID_OCT 1
#define TFW_ALIAS_V3_FW_S_F_EVID_EXT 1
#define TFW_ALIAS_V3_FW_S_F_EXTS_SEQ 2
#define TFW_ALIAS_V3_FW_S_F_EXTS_TAG 2
