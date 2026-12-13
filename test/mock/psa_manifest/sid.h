/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Host stand-in for the psa_manifest/sid.h TF-M generates from
 * src/tz/tfm/tfw_dice.yaml and installs for the non-secure side (#608 slice
 * 5): the DICE service's SID, version and stateless handle, and no more. The
 * handle's value is a test value; TF-M assigns the real one at build time.
 */
#ifndef TFW_TEST_MOCK_PSA_MANIFEST_SID_H
#define TFW_TEST_MOCK_PSA_MANIFEST_SID_H

#define TFW_DICE_SERVICE_SID     (0x00006080U)
#define TFW_DICE_SERVICE_VERSION (1U)
#define TFW_DICE_SERVICE_HANDLE  (0x40000101U)

#endif /* TFW_TEST_MOCK_PSA_MANIFEST_SID_H */
