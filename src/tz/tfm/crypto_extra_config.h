/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE partition's additions to the TF-M profile's TF-PSA-Crypto
 * configuration, appended by scripts/tfm-build.sh
 * (-DTFM_TF_PSA_CRYPTO_PLATFORM_EXTRA_CONFIG_PATH).
 *
 * The partition signs with PSA_ALG_DETERMINISTIC_ECDSA(PSA_ALG_SHA_256)
 * (src/tz/tfm/dice_crypto_psa.c, RFC 6979, as the soft tier signs), which
 * profile_medium leaves out: its P-256 ECDSA is p256-m's randomized one, and
 * psa_sign_hash answered PSA_ERROR_NOT_SUPPORTED (the partition's
 * TFW_ERR_CRYPTO) to every attestation. TF-PSA-Crypto builds the algorithm in
 * software beside the p256-m driver.
 *
 * Only DETERMINISTIC_ECDSA uses that software ECP path; every other P-256
 * operation stays on p256-m. This file is used in the arm/mps2/an521 QEMU
 * smoke build only: scripts/tfm-build.sh passes it for no other platform, so
 * the STM32H573I-DK secure image keeps TF-M's own crypto configuration.
 */
#ifndef TFW_TFM_CRYPTO_EXTRA_CONFIG_H
#define TFW_TFM_CRYPTO_EXTRA_CONFIG_H

#define PSA_WANT_ALG_DETERMINISTIC_ECDSA 1

#endif
