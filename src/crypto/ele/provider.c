/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * tfw_crypto_* over the i.MX 95 EdgeLock Enclave, through ele_mu.c.
 *
 * init opens a session, a key store and key management, generates one
 * volatile P-256 key and one volatile HMAC key, and exports the P-256 key's
 * public half once. sign takes a digest (crypto.h's contract) and asks the
 * enclave to sign it; verify_operator hands the operator key to the enclave
 * in the call, and verify_image the image's own key slot, once its hash is
 * the platform block's pin; hmac and random come from the enclave. SHA-256 is
 * the soft one. counter is not offered. Every enclave error fails closed.
 */
#include <stdint.h>
#include <string.h>

#include "tfw/boot.h"
#include "tfw/config.h"
#include "tfw/crypto.h"
#include "tfw/hal.h"
#include "tfw/progmem.h"
#include "tfw/protocol.h"
#include "tfw/status.h"
#include "tfw/types.h"

#include "../sha256.h"
#include "boot_platform.h"
#include "ele_mu.h"
#include "ele_provider.h"
#include "verify/p256_key.h"

struct ele_state {
    struct tfw_ele_chan chan;
    uint32_t session;
    uint32_t store;
    uint32_t mgmt;
    uint32_t sgen;
    uint32_t sver;
    uint32_t mac;
    uint32_t key_id;
    uint32_t mac_key_id;
    uint8_t opened; /* bit per handle held */
    uint8_t up;
};

/* The key size, under a short name for the request fields. */
#define P256_BITS TFW_ELE_KEY_BITS_P256

#define OPEN_SESSION 0x01u
#define OPEN_STORE   0x02u
#define OPEN_MGMT    0x04u
#define OPEN_SGEN    0x08u
#define OPEN_SVER    0x10u
#define OPEN_MAC     0x20u

static struct ele_state g_ele;
static struct tfw_ele_provider_dma g_dma;

struct tfw_ele_provider_dma *tfw_ele_provider_dma(void)
{
    return &g_dma;
}

uint32_t tfw_ele_provider_addr(const void *p)
{
    return (uint32_t)(uintptr_t)p;
}

/* Forget the handles, and clear the buffers once the enclave is done with
 * them. 0 when a reply is still owed: the buffers are left as they are. */
static int forget(void)
{
    memset(&g_ele, 0, sizeof(g_ele));
    if (tfw_ele_settle() != 0) {
        return 0;
    }
    memset(&g_dma, 0, sizeof(g_dma));
    return 1;
}

/* Whether a request can be made up in g_dma. Not while an earlier one is
 * unanswered: the enclave may still read its buffers and write its result.
 * Such a late result is cleared here, so no later call hands it out. Every
 * operation asks this before it touches g_dma. */
static int ready(void)
{
    if (!g_ele.up || tfw_ele_settle() != 0) {
        return 0;
    }
    memset(g_dma.rnd, 0, sizeof(g_dma.rnd));
    memset(g_dma.sig, 0, sizeof(g_dma.sig));
    memset(g_dma.mac, 0, sizeof(g_dma.mac));
    return 1;
}

/* Close whatever is open, ignoring errors, then forget. */
static void teardown(void)
{
    const struct tfw_ele_chan *c = &g_ele.chan;

    if (g_ele.opened & OPEN_MAC) {
        (void)tfw_ele_mac_close(c, g_ele.mac, NULL);
    }
    if (g_ele.opened & OPEN_SVER) {
        (void)tfw_ele_sign_ver_close(c, g_ele.sver, NULL);
    }
    if (g_ele.opened & OPEN_SGEN) {
        (void)tfw_ele_sign_gen_close(c, g_ele.sgen, NULL);
    }
    if (g_ele.opened & OPEN_MGMT) {
        (void)tfw_ele_key_mgmt_close(c, g_ele.mgmt, NULL);
    }
    if (g_ele.opened & OPEN_STORE) {
        (void)tfw_ele_key_store_close(c, g_ele.store, NULL);
    }
    if (g_ele.opened & OPEN_SESSION) {
        (void)tfw_ele_session_close(c, g_ele.session, NULL);
    }
    (void)forget();
}

static int bring_up(void)
{
    const struct tfw_ele_chan *c = &g_ele.chan;
    struct tfw_ele_key_gen k;
    struct tfw_ele_key_export x;

    if (tfw_ele_session_open(c, (uint8_t)TFW_IMX95_ELE_MU_IRQ,
                             &g_ele.session, NULL) != 0) {
        return -1;
    }
    g_ele.opened |= OPEN_SESSION;

    if (tfw_ele_key_store_open(c, g_ele.session, TFW_ELE_PROVIDER_STORE_ID,
                               TFW_ELE_PROVIDER_STORE_NONCE,
                               TFW_ELE_KEY_STORE_CREATE, &g_ele.store,
                               NULL) != 0) {
        return -1;
    }
    g_ele.opened |= OPEN_STORE;

    if (tfw_ele_key_mgmt_open(c, g_ele.store, &g_ele.mgmt, NULL) != 0) {
        return -1;
    }
    g_ele.opened |= OPEN_MGMT;

    memset(&k, 0, sizeof(k));
    k.key_id = 0u;
    k.key_type = TFW_ELE_KEY_TYPE_ECC_NIST;
    k.lifetime = TFW_ELE_LIFETIME_VOLATILE;
    k.usage = TFW_ELE_USAGE_SIGN_HASH | TFW_ELE_USAGE_VERIFY_HASH;
    k.algo = TFW_ELE_ALGO_ECDSA_SHA256;
    k.group = (uint16_t)TFW_ELE_PROVIDER_KEY_GROUP;
    k.pub_size = (uint16_t)TFW_ELE_P256_PUB_LEN;
    k.pub_addr = tfw_ele_provider_addr(g_dma.pub);
    if (tfw_ele_key_generate(c, g_ele.mgmt, &k, &g_ele.key_id, NULL) != 0) {
        return -1;
    }

    /* The HMAC key: it signs messages and does nothing else, and with no
     * public half there is nothing of it to hand back. */
    k.key_type = TFW_ELE_KEY_TYPE_HMAC;
    k.usage = TFW_ELE_USAGE_SIGN_MSG;
    k.algo = TFW_ELE_ALGO_HMAC_SHA256;
    k.pub_size = 0u;
    k.pub_addr = 0u;
    if (tfw_ele_key_generate(c, g_ele.mgmt, &k, &g_ele.mac_key_id, NULL) != 0) {
        return -1;
    }

    if (tfw_ele_sign_gen_open(c, g_ele.store, &g_ele.sgen, NULL) != 0) {
        return -1;
    }
    g_ele.opened |= OPEN_SGEN;

    if (tfw_ele_sign_ver_open(c, g_ele.session, &g_ele.sver, NULL) != 0) {
        return -1;
    }
    g_ele.opened |= OPEN_SVER;

    if (tfw_ele_mac_open(c, g_ele.store, &g_ele.mac, NULL) != 0) {
        return -1;
    }
    g_ele.opened |= OPEN_MAC;

    memset(&x, 0, sizeof(x));
    x.key_id = g_ele.key_id;
    x.key_type = TFW_ELE_KEY_TYPE_ECC_NIST;
    x.key_bits = P256_BITS;
    x.out_addr = tfw_ele_provider_addr(g_dma.key);
    x.out_size = (uint16_t)TFW_ELE_P256_PUB_LEN;
    if (tfw_ele_pub_key_export(c, g_ele.store, &x, NULL) != 0) {
        return -1;
    }
    /* The exported key must be the one generate handed back. */
    if (memcmp(g_dma.key, g_dma.pub, sizeof(g_dma.key)) != 0) {
        return -1;
    }
    return 0;
}

tfw_status_t tfw_ele_provider_init_on(uintptr_t mu)
{
    int clean = forget();

    if (mu == 0u) {
        return TFW_ERR_UNSUPPORTED;
    }
    if (!clean) {
        return TFW_ERR_CRYPTO;
    }
    g_ele.chan.mu = mu;
    if (bring_up() != 0) {
        teardown();
        return TFW_ERR_CRYPTO;
    }
    g_ele.up = 1u;
    return TFW_OK;
}

tfw_status_t tfw_crypto_init(void)
{
    if (g_ele.up) {
        return TFW_OK;
    }
    return tfw_ele_provider_init_on((uintptr_t)TFW_IMX95_ELE_MU_BASE);
}

tfw_crypto_tier_t tfw_crypto_tier(void)
{
    /* None until init has brought the enclave up, as the element providers
     * report an element that did not answer: CAPS names no key there is not. */
    return g_ele.up ? TFW_CRYPTO_SOC_ENCLAVE : TFW_CRYPTO_NONE;
}

uint16_t tfw_crypto_algorithms(void)
{
    return g_ele.up ? TFW_ALGBIT_ECDSA_P256_SHA256 : 0u;
}

tfw_status_t tfw_crypto_random(uint8_t *out, uint8_t len)
{
    int32_t rc;

    if (out == NULL) {
        return TFW_ERR_CRYPTO;
    }
    if (len == 0u) {
        return TFW_OK;
    }
    memset(out, 0, len);
    if (!ready()) {
        return TFW_ERR_CRYPTO;
    }
    rc = tfw_ele_get_random(&g_ele.chan, g_ele.session,
                            tfw_ele_provider_addr(g_dma.rnd), len, NULL);
    if (rc == 0) {
        memcpy(out, g_dma.rnd, len);
    }
    memset(g_dma.rnd, 0, sizeof(g_dma.rnd));
    return rc == 0 ? TFW_OK : TFW_ERR_CRYPTO;
}

tfw_status_t tfw_crypto_sha256(const uint8_t *data, uint16_t len,
                               uint8_t out[TFW_SHA256_LEN])
{
    tfw_sha256(data, len, out);
    return TFW_OK;
}

/* The MAC over `data` into g_dma.mac. */
static tfw_status_t mac_over(uint8_t slot, const uint8_t *data, uint16_t len)
{
    struct tfw_ele_mac g;

    if (slot != 0u) {
        return TFW_ERR_RANGE; /* one key on this tier */
    }
    if ((data == NULL && len != 0u) || !ready()) {
        return TFW_ERR_CRYPTO;
    }
    memset(&g, 0, sizeof(g));
    g.key_id = g_ele.mac_key_id;
    g.algo = TFW_ELE_ALGO_HMAC_SHA256;
    g.data_addr = tfw_ele_provider_addr(data);
    g.data_size = len;
    g.mac_addr = tfw_ele_provider_addr(g_dma.mac);
    g.mac_size = (uint16_t)sizeof(g_dma.mac);
    if (tfw_ele_mac_generate(&g_ele.chan, g_ele.mac, &g, NULL) != 0) {
        memset(g_dma.mac, 0, sizeof(g_dma.mac));
        return TFW_ERR_CRYPTO;
    }
    return TFW_OK;
}

/* `out` may overlap `data`, which the enclave reads where it is, so `out` is
 * written only once the enclave has answered or the call is refused. */
tfw_status_t tfw_crypto_hmac(uint8_t slot, const uint8_t *data, uint16_t len,
                             uint8_t out[TFW_SHA256_LEN])
{
    tfw_status_t st;

    if (out == NULL) {
        return TFW_ERR_CRYPTO;
    }
    st = mac_over(slot, data, len);
    if (st != TFW_OK) {
        memset(out, 0, TFW_SHA256_LEN);
        return st;
    }
    memcpy(out, g_dma.mac, TFW_SHA256_LEN);
    memset(g_dma.mac, 0, sizeof(g_dma.mac));
    return TFW_OK;
}

tfw_status_t tfw_crypto_sign(const uint8_t digest[TFW_SHA256_LEN],
                             uint8_t sig[TFW_SIG_LEN], uint8_t *alg_id)
{
    struct tfw_ele_sign s;

    if (digest == NULL || sig == NULL) {
        return TFW_ERR_CRYPTO;
    }
    memset(sig, 0, TFW_SIG_LEN);
    if (!ready()) {
        return TFW_ERR_CRYPTO;
    }
    memcpy(g_dma.digest, digest, sizeof(g_dma.digest));

    memset(&s, 0, sizeof(s));
    s.key_id = g_ele.key_id;
    s.key_type = TFW_ELE_KEY_TYPE_ECC_NIST;
    s.key_bits = P256_BITS;
    s.scheme = TFW_ELE_SIG_ECDSA_SHA256;
    s.digest_addr = tfw_ele_provider_addr(g_dma.digest);
    s.sig_addr = tfw_ele_provider_addr(g_dma.sig);
    s.sig_size = (uint16_t)TFW_ELE_P256_SIG_LEN;
    if (tfw_ele_sign_generate(&g_ele.chan, g_ele.sgen, &s, NULL) != 0) {
        memset(g_dma.sig, 0, sizeof(g_dma.sig));
        return TFW_ERR_CRYPTO;
    }
    memcpy(sig, g_dma.sig, TFW_SIG_LEN);
    if (alg_id != NULL) {
        *alg_id = TFW_ALG_ECDSA_P256_SHA256;
    }
    return TFW_OK;
}

tfw_status_t tfw_crypto_pubkey(uint8_t out[TFW_SIG_LEN])
{
    if (out == NULL || !g_ele.up) {
        return TFW_ERR_NOT_PROVISIONED;
    }
    memcpy(out, g_dma.key, TFW_SIG_LEN);
    return TFW_OK;
}

tfw_status_t tfw_crypto_counter(uint8_t idx, uint32_t *out)
{
    (void)idx;
    (void)out;
    return TFW_ERR_UNSUPPORTED;
}

/* Ask the enclave whether `sig` over `digest` is by the key in g_dma.peer. */
static tfw_status_t verify_by_peer(const uint8_t digest[TFW_SHA256_LEN],
                                   const uint8_t sig[TFW_SIG_LEN])
{
    struct tfw_ele_verify v;
    uint32_t verdict = 0u;

    memcpy(g_dma.digest, digest, sizeof(g_dma.digest));
    memcpy(g_dma.sig, sig, sizeof(g_dma.sig));

    memset(&v, 0, sizeof(v));
    v.key_type = TFW_ELE_KEY_TYPE_ECC_NIST;
    v.key_bits = P256_BITS;
    v.scheme = TFW_ELE_SIG_ECDSA_SHA256;
    v.key_addr = tfw_ele_provider_addr(g_dma.peer);
    v.digest_addr = tfw_ele_provider_addr(g_dma.digest);
    v.sig_addr = tfw_ele_provider_addr(g_dma.sig);
    v.key_size = (uint16_t)TFW_ELE_P256_PUB_LEN;
    v.sig_size = (uint16_t)TFW_ELE_P256_SIG_LEN;
    if (tfw_ele_sign_verify(&g_ele.chan, g_ele.sver, &v, &verdict, NULL) != 0 ||
        verdict != TFW_ELE_VERIFY_PASSED) {
        return TFW_ERR_CRYPTO;
    }
    return TFW_OK;
}

tfw_status_t tfw_crypto_verify_operator(const uint8_t digest[TFW_SHA256_LEN],
                                        const uint8_t sig[TFW_SIG_LEN],
                                        const uint8_t pubkey[TFW_SIG_LEN])
{
    if (digest == NULL || sig == NULL || pubkey == NULL || !ready()) {
        return TFW_ERR_CRYPTO;
    }
    memcpy(g_dma.peer, pubkey, sizeof(g_dma.peer));
    return verify_by_peer(digest, sig);
}

/* Copy the image key slot into g_dma.peer and hold it to the pin, the
 * platform block's pubkey_hash. The copy that is hashed is the one the
 * enclave reads. */
static tfw_status_t load_image_key(void)
{
    uint8_t             raw[TFW_BOOT_EE_BLOCK_LEN];
    uint8_t             hash[TFW_SHA256_LEN];
    tfw_boot_platform_t plat;

    /* No key provisioned is a refusal, even under a pin that names it. */
    if (tfw_boot_p256_key_load(g_dma.peer) != TFW_OK) {
        return TFW_ERR_CRYPTO;
    }
    if (tfw_hal_nvm_read(TFW_BOOT_EE_BASE, raw, TFW_BOOT_EE_BLOCK_LEN) != TFW_OK ||
        tfw_boot_platform_parse(raw, &plat) != TFW_OK) {
        return TFW_ERR_CRYPTO;
    }
    tfw_sha256(g_dma.peer, (uint16_t)sizeof(g_dma.peer), hash);
    return memcmp(hash, plat.pubkey_hash, sizeof(hash)) == 0 ? TFW_OK
                                                             : TFW_ERR_CRYPTO;
}

tfw_status_t tfw_crypto_verify_image(const uint8_t digest[TFW_SHA256_LEN],
                                     const uint8_t sig[TFW_SIG_LEN])
{
    if (digest == NULL || sig == NULL || !ready()) {
        return TFW_ERR_CRYPTO;
    }
    if (load_image_key() != TFW_OK) {
        return TFW_ERR_CRYPTO;
    }
    return verify_by_peer(digest, sig);
}
