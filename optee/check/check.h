/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * tfw-ta-check: calls the TA through the GlobalPlatform TEE Client API and
 * compares every answer to optee/testdata/vectors.h.
 */
#ifndef TFW_TA_CHECK_H
#define TFW_TA_CHECK_H

#include <stdint.h>
#include <stdio.h>
#include <tee_client_api.h>

/* A run's tally: one line a case to out, counted as passed or failed. */
struct tfw_check {
    FILE *out;
    int passed;
    int failed;
};

/* Prints "tfw-ta-check: ok <name>" or "tfw-ta-check: FAIL <name>" and counts it. */
void tfw_check_verdict(struct tfw_check *c, const char *name, int ok);

/* Zeroes op and sets its paramTypes. */
void tfw_check_op(TEEC_Operation *op, uint32_t paramTypes);

/* rc is want; an error must also be the TA's own answer (origin TRUSTED_APP). */
int tfw_check_answer(TEEC_Result rc, uint32_t origin, uint32_t want);

/* Invokes cmd with op on s and judges the answer as tfw_check_answer does. */
int tfw_check_invoke(TEEC_Session *s, uint32_t cmd, TEEC_Operation *op, uint32_t want);

/*
 * Runs every case, printing one line a case and a summary to out, each
 * starting "tfw-ta-check: ". Returns the number of cases that failed, or -1
 * when no context or no session could be had, which is printed too.
 */
int tfw_ta_check(FILE *out);

/*
 * The vault TA's cases (#1389, optee/check/vault.c), in a session opened with
 * TEEC_LOGIN_GROUP as the caller's effective group: one line a case, the
 * build values it was given, and the summary
 * "tfw-ta-check: vault PASS, <n> of <n> passed". Returns the number of cases
 * that failed, or -1 when no context or no session could be had.
 */
int tfw_vault_check(FILE *out);

#endif /* TFW_TA_CHECK_H */
