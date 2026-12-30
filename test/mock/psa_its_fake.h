/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Test controls of the host fake of PSA Internal Trusted Storage
 * (test/mock/psa_its_fake.c): one object, a count per call and one failure
 * injected per call. The object outlives a reset of the device: only
 * psa_its_fake_reset empties the store.
 */
#ifndef TFW_TEST_MOCK_PSA_ITS_FAKE_H
#define TFW_TEST_MOCK_PSA_ITS_FAKE_H

#include <stddef.h>
#include <stdint.h>
#include "psa/internal_trusted_storage.h"

/* The most the object holds. */
#define PSA_ITS_FAKE_MAX 512u

typedef enum {
    PSA_ITS_FAKE_SET,
    PSA_ITS_FAKE_GET,
    PSA_ITS_FAKE_REMOVE,
    PSA_ITS_FAKE_CALLS
} psa_its_fake_call_t;

/* No object, no call counted and no failure set. */
void psa_its_fake_reset(void);

/* The next such call answers status and changes nothing. */
void psa_its_fake_fail(psa_its_fake_call_t call, psa_status_t status);

/* The calls made since the reset, failed ones too. */
unsigned psa_its_fake_calls(psa_its_fake_call_t call);

/* The object's bytes, or NULL when there is none. */
const uint8_t *psa_its_fake_object(size_t *len);

/* An object of these bytes, whoever wrote it: under the identifier the next
 * call names. */
void psa_its_fake_put(const uint8_t *p, size_t len);

#endif /* TFW_TEST_MOCK_PSA_ITS_FAKE_H */
