/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Test controls of the host fake of the PSA Firmware Update service
 * (test/mock/psa_fwu_fake.c): one component, the non-secure image, with the
 * specification's state machine, the bytes written to its staging area, a
 * count per call and one failure injected per call.
 */
#ifndef TFW_TEST_MOCK_PSA_FWU_FAKE_H
#define TFW_TEST_MOCK_PSA_FWU_FAKE_H

#include <stddef.h>
#include <stdint.h>
#include "psa/update.h"

/* The component's max_size. */
#define PSA_FWU_FAKE_MAX_SIZE 8192u

typedef enum {
    PSA_FWU_FAKE_QUERY,
    PSA_FWU_FAKE_START,
    PSA_FWU_FAKE_WRITE,
    PSA_FWU_FAKE_FINISH,
    PSA_FWU_FAKE_CANCEL,
    PSA_FWU_FAKE_CLEAN,
    PSA_FWU_FAKE_INSTALL,
    PSA_FWU_FAKE_REQUEST_REBOOT,
    PSA_FWU_FAKE_REJECT,
    PSA_FWU_FAKE_ACCEPT,
    PSA_FWU_FAKE_CALLS
} psa_fwu_fake_call_t;

/* READY, an erased staging area, no call counted and no failure set. */
void psa_fwu_fake_reset(void);

/* The component's PSA_FWU_* state, as a reset or an earlier boot left it. */
void psa_fwu_fake_set_state(uint8_t state);
uint8_t psa_fwu_fake_state(void);

/* The next such call answers status and does nothing else, except that a write
 * or a finish that fails PSA_ERROR_INVALID_SIGNATURE leaves the component
 * FAILED, as the specification permits. */
void psa_fwu_fake_fail(psa_fwu_fake_call_t call, psa_status_t status);

/* The calls made since the reset, refused ones too. */
unsigned psa_fwu_fake_calls(psa_fwu_fake_call_t call);

/* The staging area; *len is the end of the furthest block written, before the
 * service's own padding. */
const uint8_t *psa_fwu_fake_staged(size_t *len);

#endif /* TFW_TEST_MOCK_PSA_FWU_FAKE_H */
