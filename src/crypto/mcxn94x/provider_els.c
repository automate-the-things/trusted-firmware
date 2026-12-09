/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The application's enclave tier on the MCXN947 (#426 slice 5a,
 * docs/plans/426.md): the tfw_crypto_* set over the ELS driver
 * (src/hal/cortex-m/mcxn94x/els.c), CAPS tier TFW_CRYPTO_SOC_ENCLAVE.
 *
 * tfw-boot (boot/hal/cortex-m/mcxn94x/boot_els.c) leaves the CDI in the ELS
 * slot TFW_BOOT_ELS_CDI_SLOT and hands over a zeroed CDI under tier 5. This
 * provider accepts only that handoff, then makes the DeviceID key pair in
 * another ELS slot from the CDI slot (HKDF, derivation data
 * SHA-256(TFW_DEVICEID_LABEL)) and signs with it inside ELS. No private key
 * leaves the subsystem; the public key is the copy KEYGEN returned (ELS has
 * no separate export, plan Q1).
 *
 * Not confirmed: that the CDI slot's key properties (TFW_BOOT_ELS_CDI_PROPS)
 * let ELS use it as an HKDF source. The pinned MCUXpresso SDK's ELS
 * component (docs/reference/README.md; mcuxClEls_Types.h 57-87 names the
 * property bits) states no rule for that combination; the board run (plan
 * slice 7) settles it.
 */
#include <string.h>

#include "tfw/crypto.h"
#include "tfw/protocol.h"
#include "../sha256.h"
#include "../deviceid_p256.h"
#include "../../core/handoff.h"
#include "../../core/secure_zero.h"
#include "../../hal/cortex-m/mcxn94x/els.h"
#include "../../../boot/hal/cortex-m/mcxn94x/boot_els.h"

/* The DeviceID slot: clear of tfw-boot's device key (0), level-0 (2) and
 * CDI (4) slots. */
#ifndef TFW_ELS_DEVID_SLOT
#define TFW_ELS_DEVID_SLOT 6u
#endif

/* The DeviceID's key properties, as slice 4's provider makes the same key:
 * an HKDF output that may only seed KEYGEN, then a signing key. */
#define ELS_DEVID_KP_KGSRC (TFW_ELS_KP_SIZE_256 | TFW_ELS_KP_ACTIVE | TFW_ELS_KP_UKGSRC)
#define ELS_DEVID_KP_SIGN  (TFW_ELS_KP_SIZE_256 | TFW_ELS_KP_ACTIVE | TFW_ELS_KP_UECSG)

/* ELS reads and writes through its own DMA: word-aligned buffers in RAM. */
static struct {
    uint8_t data[TFW_ELS_HKDF_DATA_LEN];
    uint8_t digest[TFW_ELS_DIGEST_LEN];
    uint8_t pub[TFW_ELS_P256_PUB_LEN];
    uint8_t sig[TFW_ELS_P256_SIG_LEN];
} __attribute__((aligned(4))) s_dma;

static uint8_t s_ready;

/* Any ELS refusal: the DeviceID slot deleted, nothing of it left in RAM. */
static void els_provider_forget(void)
{
    (void)tfw_els_delete(TFW_ELS_DEVID_SLOT);
    tfw_secure_zero(&s_dma, sizeof s_dma);
    s_ready = 0u;
}

tfw_status_t tfw_crypto_init(void)
{
    const uint8_t *tier = tfw_boot_handoff_tier();
    uint8_t        cdi[32];

    s_ready = 0u;
    if (tier == NULL) {
        return TFW_OK;          /* no tfw-boot ran: no CDI slot, unprovisioned */
    }
    /* The handoff's CDI bytes are tfw-boot's zeroes on this tier and another
     * tier's secret otherwise: drained either way, never used. */
    if (tfw_boot_handoff_take_cdi(cdi)) {
        tfw_secure_zero(cdi, sizeof cdi);
    }
    if (*tier != (uint8_t)TFW_CRYPTO_SOC_ENCLAVE) {
        return TFW_OK;          /* another tier's tfw-boot left no CDI slot */
    }

    tfw_sha256((const uint8_t *)TFW_DEVICEID_LABEL, TFW_DEVICEID_LABEL_LEN, s_dma.data);
    if (tfw_els_enable() != TFW_OK ||
        tfw_els_kdf(TFW_ELS_KDF_HKDF, TFW_BOOT_ELS_CDI_SLOT, TFW_ELS_DEVID_SLOT,
                    ELS_DEVID_KP_KGSRC, s_dma.data) != TFW_OK ||
        tfw_els_keygen(TFW_ELS_DEVID_SLOT, ELS_DEVID_KP_SIGN, s_dma.pub) != TFW_OK) {
        els_provider_forget();
        return TFW_OK;          /* an unprovisioned device still boots */
    }
    tfw_secure_zero(s_dma.data, sizeof s_dma.data);
    s_ready = 1u;
    return TFW_OK;
}

tfw_crypto_tier_t tfw_crypto_tier(void)
{
    return TFW_CRYPTO_SOC_ENCLAVE;
}

uint16_t tfw_crypto_algorithms(void)
{
    /* ES256 only: the CDI never leaves its slot, so there is no HMAC. */
    return s_ready ? (uint16_t)TFW_ALGBIT_ECDSA_P256_SHA256 : 0u;
}

tfw_status_t tfw_crypto_random(uint8_t *out, uint8_t len)
{
    (void)out;
    (void)len;
    return TFW_ERR_UNSUPPORTED;   /* no ELS random source cited (plan slice 1) */
}

tfw_status_t tfw_crypto_sha256(const uint8_t *data, uint16_t len, uint8_t out[32])
{
    tfw_sha256(data, len, out);
    return TFW_OK;
}

tfw_status_t tfw_crypto_hmac(uint8_t slot, const uint8_t *data, uint16_t len,
                             uint8_t out[32])
{
    (void)slot;
    (void)data;
    (void)len;
    (void)out;
    return TFW_ERR_UNSUPPORTED;   /* the CDI never leaves its slot */
}

tfw_status_t tfw_crypto_sign(const uint8_t digest[32], uint8_t sig[64], uint8_t *alg_id)
{
    if (!s_ready) {
        return TFW_ERR_NOT_PROVISIONED;
    }
    memcpy(s_dma.digest, digest, sizeof s_dma.digest);
    if (tfw_els_sign(TFW_ELS_DEVID_SLOT, s_dma.digest, s_dma.sig) != TFW_OK) {
        els_provider_forget();
        return TFW_ERR_CRYPTO;
    }
    memcpy(sig, s_dma.sig, sizeof s_dma.sig);
    tfw_secure_zero(s_dma.sig, sizeof s_dma.sig);
    *alg_id = TFW_ALG_ECDSA_P256_SHA256;
    return TFW_OK;
}

tfw_status_t tfw_crypto_pubkey(uint8_t out[64])
{
    if (!s_ready) {
        return TFW_ERR_NOT_PROVISIONED;
    }
    memcpy(out, s_dma.pub, sizeof s_dma.pub);
    return TFW_OK;
}

tfw_status_t tfw_crypto_counter(uint8_t idx, uint32_t *out)
{
    (void)idx;
    (void)out;
    return TFW_ERR_UNSUPPORTED;   /* no monotonic counter cited */
}

tfw_status_t tfw_crypto_verify_operator(const uint8_t digest[32],
                                        const uint8_t sig[64],
                                        const uint8_t pubkey[64])
{
    (void)digest;
    (void)sig;
    (void)pubkey;
    return TFW_ERR_UNSUPPORTED;   /* as the soft tier: no operator session */
}

tfw_status_t tfw_crypto_verify_image(const uint8_t digest[32], const uint8_t sig[64])
{
    (void)digest;
    (void)sig;
    return TFW_ERR_UNSUPPORTED;   /* tfw-boot verifies the image */
}
