# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The vault TA's sources, in the TA dev kit's sub.mk form. Its interface header is the first TA's include directory's.
global-incdirs-y += ../ta/include
srcs-y += tfw_vault_ta.c
srcs-y += tfw_vault_core.c
