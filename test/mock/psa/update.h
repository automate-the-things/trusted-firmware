/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Host declaration of the PSA Firmware Update API 1.0: only the calls, types
 * and states the update adapter (src/tz/ota_fwu_psa.c) uses, with the names,
 * the values and the field order of the specification. The TF-M build includes
 * the psa/update.h TF-M installs instead of this file.
 *
 * What the specification leaves to the implementation is chosen here: the
 * largest write is the one both TF-M platforms are built with
 * (docs/cortex-m/engineering.md), and the write alignment is larger than one
 * byte, so that a caller that ignores it is refused.
 *
 * test/mock/psa_fwu_fake.c is the service behind the calls. The status type
 * and the common values are psa/service.h's, so each has one definition.
 */
#ifndef TFW_TEST_MOCK_PSA_UPDATE_H
#define TFW_TEST_MOCK_PSA_UPDATE_H

#include <stddef.h>
#include <stdint.h>
#include "psa/service.h"

/* psa/error.h's, beyond the ones psa/service.h has. */
#define PSA_ERROR_BAD_STATE         ((psa_status_t)-137)
#define PSA_ERROR_STORAGE_FAILURE   ((psa_status_t)-146)
#define PSA_ERROR_INVALID_SIGNATURE ((psa_status_t)-149)

#define PSA_SUCCESS_REBOOT ((psa_status_t)+1)

typedef uint8_t psa_fwu_component_t;

typedef struct {
    uint8_t  major;
    uint8_t  minor;
    uint16_t patch;
    uint32_t build;
} psa_fwu_image_version_t;

#define PSA_FWU_READY     0u
#define PSA_FWU_WRITING   1u
#define PSA_FWU_CANDIDATE 2u
#define PSA_FWU_STAGED    3u
#define PSA_FWU_FAILED    4u
#define PSA_FWU_TRIAL     5u
#define PSA_FWU_REJECTED  6u
#define PSA_FWU_UPDATED   7u

/* Implementation-defined; nothing here reads it. */
typedef struct {
    uint8_t unused;
} psa_fwu_impl_info_t;

typedef struct {
    uint8_t                 state;
    psa_status_t            error;
    psa_fwu_image_version_t version;
    uint32_t                max_size;
    uint32_t                flags;
    uint32_t                location;
    psa_fwu_impl_info_t     impl;
} psa_fwu_component_info_t;

#define PSA_FWU_LOG2_WRITE_ALIGN 4u
#define PSA_FWU_MAX_WRITE_SIZE   1024u

/* The build's component ids: TF-M's psa/update.h brings them in. */
#define FWU_COMPONENT_ID_NONSECURE 1u

psa_status_t psa_fwu_query(psa_fwu_component_t component,
                           psa_fwu_component_info_t *info);
psa_status_t psa_fwu_start(psa_fwu_component_t component,
                           const void *manifest, size_t manifest_size);
psa_status_t psa_fwu_write(psa_fwu_component_t component, size_t image_offset,
                           const void *block, size_t block_size);
psa_status_t psa_fwu_finish(psa_fwu_component_t component);
psa_status_t psa_fwu_cancel(psa_fwu_component_t component);
psa_status_t psa_fwu_clean(psa_fwu_component_t component);
psa_status_t psa_fwu_install(void);
psa_status_t psa_fwu_request_reboot(void);
psa_status_t psa_fwu_reject(psa_status_t error);
psa_status_t psa_fwu_accept(void);

#endif /* TFW_TEST_MOCK_PSA_UPDATE_H */
