/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The host stand-in for TF-M's interface/include/psa/service.h (PSA Firmware
 * Framework 1.1): psa_msg_t and the two calls src/tz/tfm/tfw_dice_partition.c
 * makes. test/unit/test_dice_partition_tfm.c defines them.
 */
#ifndef TFW_TEST_PSA_SERVICE_H
#define TFW_TEST_PSA_SERVICE_H

#include <stdint.h>
#include <stddef.h>
#include "psa/client.h"

#define PSA_MAX_IOVEC 4u

typedef struct psa_msg_t {
    int32_t      type;
    psa_handle_t handle;
    int32_t      client_id;
    void        *rhandle;
    size_t       in_size[PSA_MAX_IOVEC];
    size_t       out_size[PSA_MAX_IOVEC];
} psa_msg_t;

size_t psa_read(psa_handle_t msg_handle, uint32_t invec_idx, void *buffer,
                size_t num_bytes);
void psa_write(psa_handle_t msg_handle, uint32_t outvec_idx,
               const void *buffer, size_t num_bytes);

#endif
