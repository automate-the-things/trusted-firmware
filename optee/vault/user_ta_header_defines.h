/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The vault TA's properties, read by the pinned optee_os's TA dev kit
 * (ta/user_ta_header.c). #defines only. One instance for every session, kept
 * alive after the last one closes, as tfw_vault_ta.h's lifecycle states: a
 * handle from one session works in the next session of the same client, and
 * the items end with the instance (TA_DestroyEntryPoint wipes them) or a
 * reboot. TA_DATA_SIZE, the heap the items live in, is the build's
 * TFW_VAULT_DATA_SIZE (optee/vault/Makefile).
 */
#ifndef USER_TA_HEADER_DEFINES_H
#define USER_TA_HEADER_DEFINES_H

#include <tfw_vault_ta.h>

#define TA_UUID        TFW_VAULT_TA_UUID
#define TA_FLAGS       (TA_FLAG_SINGLE_INSTANCE | TA_FLAG_MULTI_SESSION | TA_FLAG_INSTANCE_KEEP_ALIVE)
#define TA_STACK_SIZE  (2 * 1024)
#define TA_DATA_SIZE   TFW_VAULT_DATA_SIZE
#define TA_VERSION     "1.0"
#define TA_DESCRIPTION "trusted-firmware vault TA: client-bound items in secure-world RAM"

#endif /* USER_TA_HEADER_DEFINES_H */
