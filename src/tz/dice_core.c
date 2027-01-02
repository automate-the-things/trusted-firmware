/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE core (#608 slice 1), split out of the row #590 DICE service.
 *
 * The DeviceID key is the provider's key over HMAC-SHA256(UDS,
 * TFW_DEVICEID_LABEL), the seed tfw-boot derives; the alias key is over
 * HMAC-SHA256(CDI, TFW_DICE_ALIAS_LABEL), apart from the DeviceID key: the only
 * operation that signs bytes a caller chose uses the alias key, so a caller can
 * never make the DeviceID key sign anything (ruling 935).
 *
 * The alias certificate is src/caps/alias.c's. The core takes the
 * TBSCertificate's bytes from alias.c's emitter and hashes them through the
 * provider, never through alias.c's own digest, so the secure image needs no
 * SHA-256 of ours (ADR #15).
 */
#include <string.h>
#include "dice_core.h"
#include "../caps/alias.h"
#include "../caps/csr.h"
#include "../core/le32.h"
#include "../crypto/deviceid_p256.h"  /* TFW_DEVICEID_LABEL only: no code */
#include "tfw/protocol.h"

/* The certificate's own SEQUENCE header, then the TBSCertificate, whose
 * longest form is the software root's. */
#define CERT_HDR_LEN 4u
#define TBS_HEAD_MAX (CERT_HDR_LEN + TFW_ALIAS_SOFT_TBS_LEN)

static const tfw_dice_crypto_t *s_crypto;
static uint8_t                  s_ueid[TFW_ATTEST_ID_LEN];
static uint8_t                  s_fw_hash[TFW_SHA256_LEN];
/* The secure image's hash, and whether the caller gave one. */
static uint8_t                  s_s_hash[TFW_SHA256_LEN];
static uint8_t                  s_have_s_hash;
static tfw_crypto_tier_t        s_tier;
/* The tier the signed certificate and CSR name: s_tier, except for fixed
 * development inputs, which always read as a software root (notSecure). */
static tfw_crypto_tier_t        s_cert_tier;
static uint8_t                  s_ready;

void tfw_dice_core_clear(void)
{
    s_ready = 0u;
    if (s_crypto != NULL) {
        s_crypto->clear();
    }
    s_crypto = NULL;
    memset(s_ueid, 0, sizeof s_ueid);
    memset(s_fw_hash, 0, sizeof s_fw_hash);
    memset(s_s_hash, 0, sizeof s_s_hash);
    s_have_s_hash = 0u;
    s_tier = TFW_CRYPTO_SOFTWARE;
    s_cert_tier = TFW_CRYPTO_SOFTWARE;
}

/* A provider refusal: nothing the core holds is trusted after it. */
static tfw_status_t refused(void)
{
    tfw_dice_core_clear();
    return TFW_ERR_CRYPTO;
}

tfw_status_t tfw_dice_core_init(const tfw_dice_crypto_t *crypto,
                                const tfw_dice_inputs_t *in)
{
    tfw_dice_core_clear();
    if (crypto == NULL || in == NULL || in->uds == NULL || in->cdi == NULL ||
        in->ueid == NULL || in->fw_hash == NULL) {
        return TFW_ERR_RANGE;
    }
    s_crypto = crypto;
    if (crypto->derive(TFW_DICE_KEY_DEVICEID, in->uds,
                       (const uint8_t *)TFW_DEVICEID_LABEL,
                       (uint8_t)TFW_DEVICEID_LABEL_LEN) != TFW_OK ||
        crypto->derive(TFW_DICE_KEY_ALIAS, in->cdi,
                       (const uint8_t *)TFW_DICE_ALIAS_LABEL,
                       (uint8_t)TFW_DICE_ALIAS_LABEL_LEN) != TFW_OK) {
        return refused();
    }
    memcpy(s_ueid, in->ueid, sizeof s_ueid);
    memcpy(s_fw_hash, in->fw_hash, sizeof s_fw_hash);
    if (in->s_hash != NULL) {
        memcpy(s_s_hash, in->s_hash, sizeof s_s_hash);
        s_have_s_hash = 1u;
    }
    s_tier  = in->tier;
    s_cert_tier = in->dev_inputs != 0u ? TFW_CRYPTO_SOFTWARE : in->tier;
    s_ready = 1u;
    return TFW_OK;
}

static tfw_status_t put_key(tfw_dice_key_t key, uint8_t out[TFW_DICE_KEY_LEN])
{
    uint8_t pub[TFW_DICE_KEY_LEN];

    if (!s_ready) {
        return TFW_ERR_NOT_PROVISIONED;
    }
    if (s_crypto->p256_public(key, pub) != TFW_OK) {
        return refused();
    }
    memcpy(out, pub, sizeof pub);
    return TFW_OK;
}

tfw_status_t tfw_dice_core_deviceid_pub(uint8_t out[TFW_DICE_KEY_LEN])
{
    return put_key(TFW_DICE_KEY_DEVICEID, out);
}

tfw_status_t tfw_dice_core_alias_pub(uint8_t out[TFW_DICE_KEY_LEN])
{
    return put_key(TFW_DICE_KEY_ALIAS, out);
}

tfw_status_t tfw_dice_core_alias_sign(const uint8_t digest[TFW_DICE_DIGEST_LEN],
                                      uint8_t sig[TFW_DICE_SIG_LEN])
{
    uint8_t s[TFW_DICE_SIG_LEN];

    if (!s_ready) {
        return TFW_ERR_NOT_PROVISIONED;
    }
    if (s_crypto->p256_sign(TFW_DICE_KEY_ALIAS, digest, s) != TFW_OK) {
        return refused();
    }
    memcpy(sig, s, sizeof s);
    return TFW_OK;
}

/* The parts the alias certificate and the CSR share, all but the signature,
 * from secure state. The layers are the two images' own hashes; a missing one
 * stays NULL, which the version 3 template refuses. hwmodel is the caller's
 * buffer and must outlive p. */
static void set_parts(tfw_alias_parts_t *p, const uint8_t *nonce, const uint8_t *pub,
                      uint8_t hwmodel[TFW_ALIAS_HWMODEL_LEN])
{
    tfw_alias_hwmodel(s_cert_tier, hwmodel);
    p->nonce     = nonce;
    p->ueid      = s_ueid;
    p->fw_hash   = s_fw_hash;
    p->layer_fw  = s_fw_hash;
    p->layer_app = NULL;
    p->layer_s   = s_have_s_hash ? s_s_hash : NULL;
    p->hwmodel   = hwmodel;
    p->pubkey    = pub;
    p->sig       = NULL;
    p->tier      = s_cert_tier;
}

/* The TBSCertificate's digest through the provider: the bytes alias.c's
 * tfw_alias_tbs_digest hashes, taken from the front of the certificate it
 * emits (the signature, still unset, comes after them). */
static tfw_status_t tbs_digest(const tfw_alias_parts_t *p,
                               uint8_t out[TFW_SHA256_LEN], uint8_t *crypto_ok)
{
    uint8_t      head[TBS_HEAD_MAX];
    uint16_t     off = 0u, total = 0u, tbs;
    uint8_t      got = 0u;

    *crypto_ok = 1u;
    while (off < sizeof head) {
        uint16_t     left = (uint16_t)(sizeof head - off);
        uint8_t      cap  = (uint8_t)(left < TFW_DICE_PAGE_MAX ? left : TFW_DICE_PAGE_MAX);
        tfw_status_t st;

        st = tfw_alias_cert(p, off, head + off, cap, &total, &got);
        if (st != TFW_OK) {
            return st;
        }
        if (got == 0u) {
            return TFW_ERR_INTERNAL;
        }
        off = (uint16_t)(off + got);
    }
    /* SEQUENCE, two length bytes: the TBS must fit what was gathered. */
    if (head[CERT_HDR_LEN] != 0x30u || head[CERT_HDR_LEN + 1u] != 0x82u) {
        return TFW_ERR_INTERNAL;
    }
    tbs = (uint16_t)(4u + (((uint32_t)head[CERT_HDR_LEN + 2u] << 8) |
                           head[CERT_HDR_LEN + 3u]));
    if (tbs > TFW_ALIAS_SOFT_TBS_LEN) {
        return TFW_ERR_INTERNAL;
    }
    if (s_crypto->sha256(head + CERT_HDR_LEN, tbs, out) != TFW_OK) {
        *crypto_ok = 0u;
        return TFW_ERR_CRYPTO;
    }
    return TFW_OK;
}

tfw_status_t tfw_dice_core_alias_cert(const uint8_t nonce[TFW_DICE_NONCE_LEN],
                                      uint16_t off, uint8_t *out, uint32_t cap,
                                      uint16_t *total, uint8_t *got)
{
    uint8_t           pub[TFW_DICE_KEY_LEN];
    uint8_t           sig[TFW_DICE_SIG_LEN];
    uint8_t           digest[TFW_SHA256_LEN];
    uint8_t           page[TFW_DICE_PAGE_MAX];
    uint8_t           hwmodel[TFW_ALIAS_HWMODEL_LEN];
    uint16_t          t = 0u;
    uint8_t           g = 0u, crypto_ok = 1u;
    tfw_alias_parts_t p;
    tfw_status_t      st;

    if (!s_ready) {
        return TFW_ERR_NOT_PROVISIONED;
    }
    if (s_crypto->p256_public(TFW_DICE_KEY_ALIAS, pub) != TFW_OK) {
        return refused();
    }
    set_parts(&p, nonce, pub, hwmodel);
    p.sig = sig;
    /* The same two steps as alias.c's mint: the TBS digest, then its ES256
     * signature. The subject key is the alias key and the signer is the
     * DeviceID key (DICE layer 0 certifies layer 1), so the certificate
     * chains to the DeviceID public key. The TBS is built here from secure
     * state; the caller's nonce is one fixed field inside it, so the
     * DeviceID key never signs a digest the caller chose. */
    memset(sig, 0, sizeof sig);
    st = tbs_digest(&p, digest, &crypto_ok);
    if (!crypto_ok) {
        return refused();
    }
    if (st != TFW_OK) {
        return st;
    }
    if (s_crypto->p256_sign(TFW_DICE_KEY_DEVICEID, digest, sig) != TFW_OK) {
        return refused();
    }
    st = tfw_alias_cert(&p, off, page,
                        (uint8_t)(cap < TFW_DICE_PAGE_MAX ? cap : TFW_DICE_PAGE_MAX),
                        &t, &g);
    if (st != TFW_OK) {
        return st;
    }
    memcpy(out, page, g);
    *total = t;
    *got   = g;
    return TFW_OK;
}

/* The ATTEST evidence frame's fields (src/caps/attest.c, the wire's 164
 * bytes): the core lays them out itself and never takes a frame or a digest
 * from the caller. */
#define ATT_OFF_NONCE     1u
#define ATT_OFF_DEVICE_ID 17u
#define ATT_OFF_FW_HASH   33u
#define ATT_OFF_BOOTCOUNT 65u
#define ATT_OFF_UPTIME    69u
#define ATT_OFF_ALG       73u
#define ATT_OFF_SIG       74u

tfw_status_t tfw_dice_core_attest(const uint8_t nonce[TFW_ATTEST_NONCE_LEN],
                                  uint32_t boot, uint32_t uptime_ms,
                                  uint8_t out[TFW_ATTEST_LEN])
{
    uint8_t frame[TFW_ATTEST_LEN];
    uint8_t digest[TFW_DICE_DIGEST_LEN];

    if (!s_ready) {
        return TFW_ERR_NOT_PROVISIONED;
    }
    /* attest.c's layout: version, the challenge, the UEID and the firmware
     * hash from secure state, the secure caller's boot count and uptime,
     * then the AlgID and the DeviceID signature over everything before the
     * AlgID. The reserved tail stays zero. */
    memset(frame, 0, sizeof frame);
    frame[0] = TFW_ATTEST_VERSION;
    memcpy(&frame[ATT_OFF_NONCE], nonce, TFW_ATTEST_NONCE_LEN);
    memcpy(&frame[ATT_OFF_DEVICE_ID], s_ueid, TFW_ATTEST_ID_LEN);
    memcpy(&frame[ATT_OFF_FW_HASH], s_fw_hash, sizeof s_fw_hash);
    tfw_put_le32(&frame[ATT_OFF_BOOTCOUNT], boot);
    tfw_put_le32(&frame[ATT_OFF_UPTIME], uptime_ms);
    if (s_crypto->sha256(frame, (uint16_t)ATT_OFF_ALG, digest) != TFW_OK ||
        s_crypto->p256_sign(TFW_DICE_KEY_DEVICEID, digest, &frame[ATT_OFF_SIG]) != TFW_OK) {
        return refused();
    }
    /* The AlgID names the root that signed (#130), as attest.c says it: the
     * DeviceID key's ES256, marked soft on the software tier. */
    frame[ATT_OFF_ALG] = (uint8_t)(s_tier == TFW_CRYPTO_SOFTWARE
                                   ? TFW_ALG_ECDSA_P256_SHA256_SOFT
                                   : TFW_ALG_ECDSA_P256_SHA256);
    memcpy(out, frame, sizeof frame);
    return TFW_OK;
}

tfw_status_t tfw_dice_core_csr(const uint8_t nonce[TFW_DICE_NONCE_LEN],
                               uint8_t sig[TFW_DICE_SIG_LEN])
{
    uint8_t           pub[TFW_DICE_KEY_LEN];
    uint8_t           s[TFW_DICE_SIG_LEN];
    uint8_t           digest[TFW_DICE_DIGEST_LEN];
    uint8_t           cri[TFW_CSR_CRI_LEN];
    uint8_t           hwmodel[TFW_ALIAS_HWMODEL_LEN];
    uint16_t          off = 0u, total = 0u;
    uint8_t           got = 0u;
    tfw_alias_parts_t p;

    if (!s_ready) {
        return TFW_ERR_NOT_PROVISIONED;
    }
    if (s_crypto->p256_public(TFW_DICE_KEY_ALIAS, pub) != TFW_OK) {
        return refused();
    }
    /* csr.c's CertificationRequestInfo: the subject key is the key that
     * signs it, the alias key the certificate for the same nonce names; the
     * 273 claim is the firmware hash that certificate carries. Emitted
     * whole here and hashed through the provider. The DeviceID key has no
     * part in it: the ATTEST frame and the alias certificate are all it
     * signs. */
    set_parts(&p, nonce, pub, hwmodel);
    do {
        uint16_t     left = (uint16_t)(sizeof cri - off);
        uint8_t      cap  = (uint8_t)(left < TFW_DICE_PAGE_MAX ? left : TFW_DICE_PAGE_MAX);
        tfw_status_t st   = tfw_csr_cri(&p, off, cri + off, cap, &total, &got);

        if (st != TFW_OK) {
            return st;
        }
        if (got == 0u || total > sizeof cri) {
            return TFW_ERR_INTERNAL;
        }
        off = (uint16_t)(off + got);
    } while (off < total);
    if (s_crypto->sha256(cri, total, digest) != TFW_OK ||
        s_crypto->p256_sign(TFW_DICE_KEY_ALIAS, digest, s) != TFW_OK) {
        return refused();
    }
    memcpy(sig, s, sizeof s);
    return TFW_OK;
}
