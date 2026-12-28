# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# tfw-ta-check for the guest. mk/optee.mk calls it with CROSS_COMPILE (the toolchain the pinned OP-TEE build fetched), TEEC_EXPORT (the usr directory where Buildroot staged libteec and tee_client_api.h), SYSROOT and O (an output directory in OPTEE_CACHE, so nothing is written in the checkout).
# TFW_VAULT_DATA_SIZE and TFW_VAULT_MAINT_LOGIN are the values the vault TA was built with (#1389): mk/optee.mk hands optee/vault's make the same ones, and vault.c prints them and checks the heap against the first.
TFW_VAULT_DATA_SIZE ?= 65536
TFW_VAULT_MAINT_LOGIN ?= 0

CC      := $(CROSS_COMPILE)gcc
CFLAGS  := -std=c11 -O2 -Wall -Wextra -Werror -Wconversion --sysroot=$(SYSROOT) \
           -I../ta/include -I$(TEEC_EXPORT)/include \
           -DTFW_VAULT_DATA_SIZE=$(TFW_VAULT_DATA_SIZE)u \
           -DTFW_VAULT_MAINT_LOGIN=$(TFW_VAULT_MAINT_LOGIN)
LDFLAGS := -L$(TEEC_EXPORT)/lib
SRCS    := main.c check.c vault.c

BUILD   := $(CC) $(CFLAGS) $(LDFLAGS) -lteec

$(O)/tfw-ta-check: $(SRCS) check.h ../ta/include/tfw_ta.h ../testdata/vectors.h \
                   ../ta/include/tfw_vault_ta.h ../testdata/vault_vectors.h $(O)/tfw-ta-check.cmd
	$(CC) $(CFLAGS) -o $@ $(SRCS) $(LDFLAGS) -lteec

# The command it is built with, rewritten only when that changes (another heap size, toolchain or sysroot), so a warm O rebuilds the checker for it.
$(O)/tfw-ta-check.cmd: FORCE
	@mkdir -p $(O)
	@printf '%s\n' '$(BUILD)' | cmp -s - $@ || printf '%s\n' '$(BUILD)' > $@

.PHONY: FORCE
