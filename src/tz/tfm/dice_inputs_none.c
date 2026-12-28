/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE partition's inputs in any build but a development one (#608 slice
 * 4b): nothing provisions a UDS yet, so the core stays uninitialised and every
 * message answers TFW_ERR_NOT_PROVISIONED. src/tz/tfm/CMakeLists.txt compiles
 * dice_inputs_dev.c in its place only when TFW_DICE_DEV_INPUTS is on.
 */
#include "dice_partition.h"

tfw_status_t tfw_dice_partition_inputs(void)
{
    return TFW_ERR_NOT_PROVISIONED;
}
