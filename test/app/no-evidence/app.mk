# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# An application that reports no evidence, for `make integration-test-boot-4`.
APP_NAME := no-evidence
APP_SRCS := no_evidence.c
# A version-3 build refuses an application that names no reference, and a
# reference of 32 zero bytes: this one is a value the image never reports, so
# the "app" layer of its certificate cannot match its reference CoSWID.
APP_EVIDENCE_REF := a0a1a2a3a4a5a6a7a8a9aaabacadaeafb0b1b2b3b4b5b6b7b8b9babbbcbdbebf
