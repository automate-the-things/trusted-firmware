/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Real P-256 for the ELS register model (els_model.h, row #426 slice 4): the
 * hooks the DICE provider's suites install so a derived key is a key, its
 * public point is on the curve and every signature verifies.
 *
 * Each slot holds a 32-byte seed. At reset every slot holds the model's
 * device key (DUK seed and properties): which slot the part keeps it in is
 * not confirmed (plan Q1), so the suites take the provider's choice from the
 * commands it issues, never from a slot number of their own. KDELETE zeroes
 * the seed; HKDF and CKDF write HMAC-SHA256(seed[src], data) into dst as the
 * model's stand-in for ELS's derivation; KEYGEN and ECSIGN are
 * src/crypto/deviceid_p256.c over the slot's seed (RFC 6979, so a signature
 * is the soft tier's for the same seed).
 *
 * DMA the suite did not map is the provider's own static RAM: the model
 * rebuilds the pointer from the 32-bit bus address and the upper half of one
 * of this image's static addresses.
 */
#ifndef TFW_MCXN_ELS_MODEL_P256_H
#define TFW_MCXN_ELS_MODEL_P256_H

#include "els_model.h"
#include "sha256.h"
#include "deviceid_p256.h"

#define ELS_DUK_PROPS (TFW_ELS_KP_SIZE_256 | TFW_ELS_KP_ACTIVE | TFW_ELS_KP_UDUK | \
                       TFW_ELS_KP_UCKDF | TFW_ELS_KP_UHKDF)

static uint8_t slot_seed[TFW_ELS_SLOTS][32];
static const uint8_t DUK_SEED[32] = {
    0x4d, 0x43, 0x58, 0x4e, 0x39, 0x34, 0x37, 0x2d, 0x44, 0x55, 0x4b, 0x2d,
    0x6d, 0x6f, 0x64, 0x65, 0x6c, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66,
    0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee
};

static int p256_kdf(uint32_t src, uint32_t dst, int hkdf, const uint8_t *data)
{
    tfw_hmac_sha256(slot_seed[src], 32u, data,
                    hkdf ? TFW_ELS_HKDF_DATA_LEN : TFW_ELS_CKDF_DATA_LEN, slot_seed[dst]);
    return 0;
}

static int p256_keygen(uint32_t slot, uint8_t pub[TFW_ELS_P256_PUB_LEN])
{
    return tfw_deviceid_p256_public(slot_seed[slot], pub) ? 0 : 1;
}

static int p256_sign(uint32_t slot, const uint8_t digest[TFW_ELS_DIGEST_LEN],
                     uint8_t sig[TFW_ELS_P256_SIG_LEN])
{
    return tfw_deviceid_p256_sign(slot_seed[slot], digest, sig) ? 0 : 1;
}

static void p256_kdelete(uint32_t slot)
{
    memset(slot_seed[slot], 0, sizeof slot_seed[slot]);
}

static uint8_t *p256_resolve(uint32_t bus, size_t n)
{
    uintptr_t hi = (uintptr_t)(void *)slot_seed & ~(uintptr_t)0xFFFFFFFFu;

    (void)n;
    return (uint8_t *)(hi | (uintptr_t)bus);
}

static const els_hooks_t P256_HOOKS = { p256_kdf, p256_keygen, p256_sign, p256_kdelete };

/* Resets the model with the device key in every slot and the hooks set. */
static void els_model_p256_reset(const els_hooks_t *hooks)
{
    uint32_t n;

    memset(els, 0, sizeof els);
    refclk = ahbset2 = 0u;
    nlog = ncmd = ndma = 0;
    pending = 0;
    err_cmd = hang_cmd = 0;
    for (n = 0; n < TFW_ELS_SLOTS; n++) {
        *ks(n) = ELS_DUK_PROPS;
        memcpy(slot_seed[n], DUK_SEED, 32u);
    }
    els_hooks = hooks;
    els_resolve = p256_resolve;
}

#endif /* TFW_MCXN_ELS_MODEL_P256_H */
