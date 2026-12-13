/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Host fake of the PSA client API (#608 slice 5): only what the non-secure
 * client src/tz/dice_client_psa.c uses, and no more. The layout and the call
 * are PSA FF-M 1.1's; the non-secure build includes the psa/client.h TF-M
 * installs for the non-secure side instead of this file.
 *
 * The status and handle types and the PSA_* status values are the service
 * fake's (psa/service.h), so a test binary that links the client and the
 * partition sees one definition of each, as TF-M's own headers share them.
 * The test defines psa_call: it hands each call to the partition's dispatch.
 */
#ifndef TFW_TEST_MOCK_PSA_CLIENT_H
#define TFW_TEST_MOCK_PSA_CLIENT_H

#include <stddef.h>
#include <stdint.h>
#include "psa/service.h"

typedef struct psa_invec {
    const void *base;
    size_t      len;
} psa_invec;

typedef struct psa_outvec {
    void  *base;
    size_t len;  /* in: the room; out: the bytes the service wrote */
} psa_outvec;

psa_status_t psa_call(psa_handle_t handle, int32_t type,
                      const psa_invec *in_vec, size_t in_len,
                      psa_outvec *out_vec, size_t out_len);

#endif /* TFW_TEST_MOCK_PSA_CLIENT_H */
