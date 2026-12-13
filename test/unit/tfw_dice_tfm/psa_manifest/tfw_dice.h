/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The host stand-in for the psa_manifest/tfw_dice.h TF-M generates from
 * src/tz/tfm/tfw_dice.yaml for an SFN partition: its init and its one
 * service function.
 */
#ifndef TFW_TEST_PSA_MANIFEST_TFW_DICE_H
#define TFW_TEST_PSA_MANIFEST_TFW_DICE_H

#include "psa/service.h"

psa_status_t tfw_dice_partition_init(void);
psa_status_t tfw_dice_service_sfn(const psa_msg_t *msg);

#endif
