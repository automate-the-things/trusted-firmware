/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Host declarations of the PSA Internal Trusted Storage API (#1692): only the
 * calls, types and values src/tz/ota_fwu_record.c uses, and no more. The TF-M
 * build includes TF-M's own psa/internal_trusted_storage.h instead of this
 * file.
 */
#ifndef TFW_TEST_MOCK_PSA_INTERNAL_TRUSTED_STORAGE_H
#define TFW_TEST_MOCK_PSA_INTERNAL_TRUSTED_STORAGE_H

#include <stddef.h>
#include <stdint.h>
#include "psa/service.h"

typedef uint64_t psa_storage_uid_t;
typedef uint32_t psa_storage_create_flags_t;

#define PSA_STORAGE_FLAG_NONE ((psa_storage_create_flags_t)0u)

/* Creates the object, or replaces it whole. */
psa_status_t psa_its_set(psa_storage_uid_t uid, size_t data_length, const void *p_data,
                         psa_storage_create_flags_t create_flags);
/* Up to data_size bytes from data_offset; *p_data_length is what was read. */
psa_status_t psa_its_get(psa_storage_uid_t uid, size_t data_offset, size_t data_size,
                         void *p_data, size_t *p_data_length);
psa_status_t psa_its_remove(psa_storage_uid_t uid);

#endif /* TFW_TEST_MOCK_PSA_INTERNAL_TRUSTED_STORAGE_H */
