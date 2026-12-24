# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The vault TA (#1389), built with the pinned optee_os's TA dev kit as optee/ta is: the caller passes TA_DEV_KIT_DIR, CROSS_COMPILE and O. BINARY is the vault UUID of optee/ta/include/tfw_vault_ta.h.
# TFW_VAULT_DATA_SIZE is the TA's heap in bytes (TA_DATA_SIZE), the room the items share.
# TFW_VAULT_MAINT_LOGIN and TFW_VAULT_MAINT_UUID (16 comma-separated bytes, timeLow first) are the one maintenance identity. The default login 0 is TEEC_LOGIN_PUBLIC, which no session may hold, so a build that names none has no maintenance identity.
# CPPFLAGS reaches every file the dev kit compiles, its user_ta_header.c included.
BINARY = 5d6a0cd6-896f-4bf2-853c-320dfd1fd741

TFW_VAULT_DATA_SIZE ?= 65536
TFW_VAULT_MAINT_LOGIN ?= 0
TFW_VAULT_MAINT_UUID ?= 0

CPPFLAGS += -DTFW_VAULT_DATA_SIZE=$(TFW_VAULT_DATA_SIZE)
CPPFLAGS += -DTFW_VAULT_MAINT_LOGIN=$(TFW_VAULT_MAINT_LOGIN)
CPPFLAGS += -DTFW_VAULT_MAINT_UUID=$(TFW_VAULT_MAINT_UUID)

include $(TA_DEV_KIT_DIR)/mk/ta_dev_kit.mk
