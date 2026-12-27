# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The example application's build description, read by mk/app.mk.
APP_NAME := heartbeat
APP_SRCS := example.c
# example.c defines tfw_app_command (APP_CMD op 0x00, the blink count).
APP_COMMANDS := yes
# The evidence example.c's tfw_app_evidence supplies (0xE0 to 0xFF): the
# "app" layer's reference, which make coswid-ref writes beside the image.
APP_EVIDENCE_REF := e0e1e2e3e4e5e6e7e8e9eaebecedeeeff0f1f2f3f4f5f6f7f8f9fafbfcfdfeff
