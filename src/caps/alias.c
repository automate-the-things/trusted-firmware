/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The alias certificate: a DICE Evidence carrier the device mints for itself.
 *
 * ATTEST_CERT(nonce[32])  mints a fresh certificate and returns page 0
 * ATTEST_CERT(page)       returns a later page of the certificate just minted
 *
 * WHY A CERTIFICATE AT ALL. TCG DICE Attestation Architecture r23 section 6.1.4
 * puts the verifier's challenge in tcg-dice-UCCS-evidence, an extension that
 * carries no signature of its own -- "the certificate signature authenticates,
 * and integrity protects UCCS contents". So there has to be a certificate, and
 * its subject has to be this device, and the DeviceID key in the element has to
 * sign it. That is an alias certificate, which is what DICE layering calls the
 * thing an ECA key issues on behalf of the layer above it.
 *
 * WHY THE DEVICE BUILDS THE WHOLE TBS AND NOT JUST A SIGNATURE. A gateway could
 * assemble a TBSCertificate and hand the device a digest to sign, and it would
 * be less code here. It would also mean the device cannot know what it attested
 * to: a signature over 32 opaque bytes is a signature over anything the holder
 * of those bytes says it is. docs/security/threat-model.md draws the
 * containment boundary at "the gateway relays device-signed evidence verbatim
 * and never re-signs it", and that boundary is only real if the device
 * determines the content. So the TBS is built here, byte for byte, and the only
 * thing that crosses the bus into the element is a digest of bytes this file
 * produced.
 *
 * WHY A TEMPLATE. Every field of the TBS except three is the same in every
 * certificate this firmware will ever issue -- the algorithm identifiers, the
 * names, the validity, the extension's OID and every DER length around it. A
 * template is 264 bytes of flash and a table of steps for src/caps/tmpl.c to
 * walk; a general DER writer is a length stack, a two-pass size computation and
 * a class of bug where the lengths and the contents disagree. The builder is
 * already the largest thing this firmware gained; a general writer is not a
 * close call.
 *
 * THE THREE HOLES are the serial number, the subject public key and the claims
 * set. The first two sit inside the prefix; the claims set is the last thing in
 * the TBS, so it is appended rather than patched, which is why the template
 * stops at 264 bytes and carries no room for it.
 *
 * WHAT THE SPEC ASKS FOR THAT THIS CANNOT GIVE. Section 6.1.4 says the issuer
 * MUST ensure that non-constant elements of the extension contributed to the
 * CDI that generated the subject key. The ueid and the firmware measurement do:
 * they are DICE inputs, fixed before the CDI exists. THE NONCE DOES NOT, and on
 * this class of part it cannot -- the CDI is computed at boot and the challenge
 * arrives afterwards, and satisfying the letter would need a subject key
 * derived per challenge, which an ATECC608A will not do: there is no command
 * that turns an arbitrary secret into a P-256 private key inside the part, and
 * a key derived outside it is a key that left it. What binds the nonce here is
 * the certificate signature over a TBS that contains it, which is the
 * protection section 6.1.4 itself names for UCCS contents. The deviation is
 * stated in docs/dice-attestation/architecture.md rather than buried.
 */

#include <string.h>
#include "alias.h"
#include "alias_tmpl.h"
#include "attest.h"
#include "../core/app_runner.h"
#include "tmpl.h"
#include "tfw/config.h"
#include "tfw/crypto.h"
#include "tfw/progmem.h"
#include "tfw/protocol.h"
#include "../crypto/sha256.h"

/*
 * The template itself -- the TBS prefix, the software root's prefix and the two
 * step tables that walk them -- is the claims-set version's, behind
 * alias_tmpl.h: alias_tmpl_v1.c in every image today. The holes, the lengths
 * and the assertions that pin them are there with the bytes they describe.
 */
#define TBS_LEN         TFW_ALIAS_TBS_LEN
#define SOFT_TBS_LEN    TFW_ALIAS_SOFT_TBS_LEN
#define SIG_ALG_LEN     TFW_ALIAS_SIG_ALG_LEN
#define STEPS           tfw_alias_tmpl_steps
#define SOFT_STEPS      tfw_alias_tmpl_soft_steps
#define SOFT_PREFIX     tfw_alias_tmpl_soft_prefix
#define CERT_STEPS      ((uint8_t)TFW_ALIAS_CERT_STEPS)
#define TBS_STEPS       ((uint8_t)(CERT_STEPS - 1u))
#define SOFT_CERT_STEPS ((uint8_t)TFW_ALIAS_SOFT_CERT_STEPS)
#define SOFT_TBS_STEPS  ((uint8_t)(SOFT_CERT_STEPS - 1u))

tfw_status_t tfw_alias_sources(const tfw_alias_parts_t *p, const uint8_t *own,
                             uint8_t uccs[TFW_ALIAS_CLAIMS_LEN],
                             const uint8_t *src[TFW_ALIAS_SRC_COUNT])
{
    tfw_writer_t uw;
    tfw_status_t st;

    tfw_writer_init(&uw, uccs, (uint8_t)TFW_ALIAS_CLAIMS_LEN);
    st = tfw_alias_tmpl_claims(&uw, p);
    if (st != TFW_OK) {
        return st;
    }
    /* The template's length fields were computed for exactly
     * TFW_ALIAS_CLAIMS_LEN bytes. A claims set of any other length would
     * produce a certificate whose DER lengths describe a different document
     * than the one that follows them -- which is the failure mode that parses
     * somewhere and means nothing. */
    if (tfw_writer_len(&uw) != TFW_ALIAS_CLAIMS_LEN) {
        return TFW_ERR_INTERNAL;
    }
    src[TFW_ALIAS_SRC_TBS]    = tfw_alias_tmpl_prefix;
    src[TFW_ALIAS_SRC_OWN]    = own;
    src[TFW_ALIAS_SRC_NONCE]  = p->nonce;
    src[TFW_ALIAS_SRC_PUBKEY] = p->pubkey;
    src[TFW_ALIAS_SRC_UCCS]   = uccs;
    return TFW_OK;
}

/*
 * One half of an ECDSA signature as a DER INTEGER.
 *
 * The element hands back r and s as fixed 32-byte big-endian values; DER wants
 * them minimally encoded and signed. So leading zero bytes come off, and a zero
 * goes back on when the first remaining byte has its high bit set. The loop
 * stops at 31 rather than 32 so an all-zero value encodes as 02 01 00 -- a
 * one-byte zero -- instead of an INTEGER with no content, which no parser
 * accepts.
 */
static uint8_t int_content_len(const uint8_t *v)
{
    uint8_t i = 0u;

    while (i < 31u && v[i] == 0u) {
        i++;
    }
    return (uint8_t)((v[i] & 0x80u) ? (33u - i) : (32u - i));
}

static void put_int(tfw_emit_t *e, const uint8_t *v)
{
    uint8_t i = 0u;
    uint8_t n = int_content_len(v);

    while (i < 31u && v[i] == 0u) {
        i++;
    }
    tfw_emit_put(e, 0x02u);
    tfw_emit_put(e, n);
    if (v[i] & 0x80u) {
        tfw_emit_put(e, 0x00u);
    }
    while (i < 32u) {
        tfw_emit_put(e, v[i++]);
    }
}

/* Whether the certificate is SOFT_STEPS's rather than STEPS's. Only the
 * software root sets notSecure and names the software root type in
 * vendorInfo; only the hardware tiers, each named below, leave the flags
 * clear and name a hardware root. A tier that is not one of them -- the
 * software root, TFW_CRYPTO_NONE, or a value this build does not know --
 * takes the software template: no tier claims a hardware root by default. */
static uint8_t soft_root(const tfw_alias_parts_t *p)
{
    switch (p->tier) {
    case TFW_CRYPTO_SECURE_ELEMENT:
    case TFW_CRYPTO_TPM2:
    case TFW_CRYPTO_TRUSTZONE:
    case TFW_CRYPTO_SOC_ENCLAVE:
        return 0u;
    default:
        /* TFW_CRYPTO_SOFTWARE, TFW_CRYPTO_NONE and any value this build does
         * not know: never a hardware root. */
        return 1u;
    }
}

static tfw_status_t emit_cert(tfw_emit_t *e, const tfw_alias_parts_t *p)
{
    /* ECDSA-Sig-Value SEQUENCE content, then the BIT STRING that wraps it with
     * a leading count of unused bits. Both stay under 128, so both take a
     * one-byte length; only the outermost SEQUENCE needs two, and it always
     * needs two because the certificate never falls below 256 bytes. */
    uint8_t  sv   = (uint8_t)(4u + int_content_len(p->sig)
                                 + int_content_len(&p->sig[32]));
    uint8_t  bits = (uint8_t)(3u + sv);
    uint8_t  soft = soft_root(p);
    uint16_t body = (uint16_t)((soft ? SOFT_TBS_LEN : TBS_LEN)
                               + SIG_ALG_LEN + 2u + bits);
    uint8_t        uccs[TFW_ALIAS_CLAIMS_LEN];
    const uint8_t *src[TFW_ALIAS_SRC_COUNT];
    tfw_status_t   st;

    st = tfw_alias_sources(p, soft ? SOFT_PREFIX : NULL, uccs, src);
    if (st != TFW_OK) {
        return st;
    }

    tfw_emit_put(e, 0x30u);
    tfw_emit_put(e, 0x82u);
    tfw_emit_put(e, (uint8_t)(body >> 8));
    tfw_emit_put(e, (uint8_t)body);

    tfw_tmpl_emit(e, soft ? SOFT_STEPS : STEPS,
                  soft ? SOFT_CERT_STEPS : CERT_STEPS, src);

    tfw_emit_put(e, 0x03u);
    tfw_emit_put(e, bits);
    tfw_emit_put(e, 0x00u);   /* unused bits */
    tfw_emit_put(e, 0x30u);
    tfw_emit_put(e, sv);
    put_int(e, p->sig);
    put_int(e, &p->sig[32]);
    return TFW_OK;
}

tfw_status_t tfw_alias_tbs_digest(const tfw_alias_parts_t *p,
                                uint8_t out[TFW_SHA256_LEN])
{
    uint8_t        soft = soft_root(p);
    uint8_t        uccs[TFW_ALIAS_CLAIMS_LEN];
    const uint8_t *src[TFW_ALIAS_SRC_COUNT];
    tfw_status_t   st;

    st = tfw_alias_sources(p, soft ? SOFT_PREFIX : NULL, uccs, src);
    if (st != TFW_OK) {
        return st;
    }
    tfw_tmpl_digest(soft ? SOFT_STEPS : STEPS,
                    soft ? SOFT_TBS_STEPS : TBS_STEPS, src, out);
    return TFW_OK;
}

tfw_status_t tfw_alias_cert(const tfw_alias_parts_t *p, uint16_t off,
                          uint8_t *out, uint8_t cap,
                          uint16_t *total, uint8_t *got)
{
    tfw_emit_t   e;
    tfw_status_t st;

    memset(&e, 0, sizeof e);
    e.out  = out;
    e.from = off;
    e.cap  = cap;
    st = emit_cert(&e, p);
    if (st != TFW_OK) {
        return st;
    }
    /* Past the end is a refusal, not an empty page. A host that asked for a
     * page it should not have asked for has lost count, and telling it so is
     * more use than handing it nothing and letting it conclude the certificate
     * ended there. */
    if (off >= e.pos) {
        return TFW_ERR_RANGE;
    }
    *total = e.pos;
    *got   = e.got;
    return TFW_OK;
}

/* ------------------------------------------------------------ the command */

/*
 * What is kept between the mint and the pages that follow it.
 *
 * The certificate is not: it is regenerated for every page from these, which is
 * the whole reason it fits. The public key IS kept, because fetching it from
 * the element costs a wake, a GenKey and a sleep -- 115 ms of bus time that
 * would otherwise be paid eight times over for a document that cannot change
 * between pages. The measurement is kept because an application's evidence is
 * its own to compute and may differ from one call to the next; read once per
 * page, it could put one value in the signed bytes and another in a later page.
 * ATTEST_CSR reads it for the same reason (tfw_alias_measurement_for).
 */
static uint8_t nonce[TFW_ALIAS_NONCE_LEN];
static uint8_t pubkey[TFW_ALIAS_POINT_LEN];
static uint8_t measurement[TFW_SHA256_LEN];
/* Version 3's layers and root, kept for the same reason as the measurement:
 * the firmware's hash, the application's evidence (zeros when it supplies
 * none) and hwmodel, as the mint took them. Versions 1 and 2 never read them,
 * so an image that links their template keeps none of the 72 bytes: on the
 * atmega328p they are what the RAM budget cannot spare. Only the version-3
 * headers (alias_tmpl_v3.h, alias_tmpl_v3_app.h) define
 * TFW_ALIAS_V3_LAYER_APP. */
#ifdef TFW_ALIAS_V3_LAYER_APP
#define ALIAS_KEEPS_LAYERS 1
_Static_assert(TFW_APP_EVIDENCE_LEN == TFW_SHA256_LEN,
               "the application's evidence is not one 32-byte layer hash");
static uint8_t layer_fw[TFW_SHA256_LEN];
static uint8_t layer_app[TFW_SHA256_LEN];
static uint8_t hwmodel[TFW_ALIAS_HWMODEL_LEN];
#else
#define ALIAS_KEEPS_LAYERS 0
#endif
static uint8_t sig[TFW_SIG_LEN];
static uint8_t have_cert;

void tfw_alias_reset_state(void)
{
    memset(nonce, 0, sizeof nonce);
    memset(pubkey, 0, sizeof pubkey);
    memset(measurement, 0, sizeof measurement);
#if ALIAS_KEEPS_LAYERS
    memset(layer_fw, 0, sizeof layer_fw);
    memset(layer_app, 0, sizeof layer_app);
    memset(hwmodel, 0, sizeof hwmodel);
#endif
    memset(sig, 0, sizeof sig);
    have_cert = 0u;
}

tfw_status_t tfw_alias_measurement_for(const uint8_t *b,
                                       uint8_t out[TFW_SHA256_LEN])
{
    /* The nonce is the verifier's, public and already on the wire, so a
     * comparison that stops early tells nobody anything they lack. */
    if (!have_cert || memcmp(nonce, b, sizeof nonce) != 0) {
        return TFW_ERR_BAD_ARGC;
    }
    memcpy(out, measurement, sizeof measurement);
    return TFW_OK;
}

tfw_status_t tfw_alias_layers_for(const uint8_t *b, tfw_alias_parts_t *p)
{
    if (!have_cert || memcmp(nonce, b, sizeof nonce) != 0) {
        return TFW_ERR_BAD_ARGC;
    }
#if ALIAS_KEEPS_LAYERS
    p->layer_fw  = layer_fw;
    p->layer_app = layer_app;
    p->hwmodel   = hwmodel;
#else
    p->layer_fw  = NULL;
    p->layer_app = NULL;
    p->hwmodel   = NULL;
#endif
    return TFW_OK;
}

void tfw_alias_hwmodel(tfw_crypto_tier_t tier, uint8_t out[TFW_ALIAS_HWMODEL_LEN])
{
    out[0] = 0x74u;   /* "tfw" */
    out[1] = 0x66u;
    out[2] = 0x77u;
    out[3] = 0x00u;
    out[4] = 0x00u;
    out[5] = 0x00u;
    out[6] = (uint8_t)TFW_BOARD_ID;
    out[7] = (uint8_t)tier;
}

static void gather(tfw_alias_parts_t *p)
{
    p->nonce     = nonce;
    p->ueid      = tfw_attest_device_id();
    p->fw_hash   = measurement;
#if ALIAS_KEEPS_LAYERS
    p->layer_fw  = layer_fw;
    p->layer_app = layer_app;
    p->hwmodel   = hwmodel;
#else
    p->layer_fw  = NULL;
    p->layer_app = NULL;
    p->hwmodel   = NULL;
#endif
    p->pubkey    = pubkey;
    p->sig       = sig;
    p->tier      = tfw_crypto_tier();
}

static tfw_status_t mint(const uint8_t *challenge)
{
    uint8_t          digest[TFW_SHA256_LEN];
    uint8_t          alg = TFW_ALG_NONE;
    tfw_alias_parts_t p;
    tfw_status_t      st;

    /* Cleared first. A failed mint that left the previous certificate
     * reachable would serve pages of a document bound to a nonce the host has
     * already moved on from, and the failure would look like a stale read
     * rather than the refusal it is. */
    have_cert = 0u;
    memcpy(nonce, challenge, sizeof nonce);

    /* The subject key. On a tier with no asymmetric key at all this is where
     * the command stops, with TFW_ERR_UNSUPPORTED from the provider -- the
     * software tier's identity is an HMAC and there is nothing to certify. An
     * element that is present but has no key answers TFW_ERR_NOT_PROVISIONED,
     * and both travel back to the host unaltered. */
    st = tfw_crypto_pubkey(pubkey);
    if (st != TFW_OK) {
        return st;
    }

    /* The application's evidence, read once per mint: the measurement is
     * tfw_attest_measurement's (the evidence, else the firmware's hash), and
     * version 3's layers are each their own: "fw" the firmware's hash, "app"
     * the evidence, or 32 zero bytes when it supplies none -- a value that
     * never matches a reference digest (ADR decision 2), where the firmware's
     * hash in its place would pass for the application's. */
#if ALIAS_KEEPS_LAYERS
    memcpy(layer_fw, tfw_attest_fw_hash(), sizeof layer_fw);
    if (tfw_app_runner_evidence(layer_app) == TFW_OK) {
        memcpy(measurement, layer_app, sizeof layer_app);
    } else {
        memset(layer_app, 0, sizeof layer_app);
        memcpy(measurement, layer_fw, sizeof layer_fw);
    }
    tfw_alias_hwmodel(tfw_crypto_tier(), hwmodel);
#else
    tfw_attest_measurement(measurement);
#endif
    /* Whatever the claims-set version binds beyond the parts, taken once here
     * and kept: a page request and ATTEST_CSR re-encode from it and never take
     * it again. A refusal leaves have_cert 0. */
    st = tfw_alias_tmpl_take();
    if (st != TFW_OK) {
        return st;
    }
    gather(&p);
    st = tfw_alias_tbs_digest(&p, digest);
    if (st != TFW_OK) {
        return st;
    }
    st = tfw_crypto_sign(digest, sig, &alg);
    if (st != TFW_OK) {
        return st;
    }
    /* The template names ecdsa-with-SHA256 in two places and cannot say
     * anything else. A provider that signed with something else would produce a
     * certificate that lies about its own algorithm, so the answer is a refusal
     * rather than a document a verifier would reject for the wrong reason. */
    if (alg != TFW_ALG_ECDSA_P256_SHA256) {
        return TFW_ERR_UNSUPPORTED;
    }

    have_cert = 1u;
    return TFW_OK;
}

/*
 * PAGED, exactly as ATTEST is and for the same reason: the document is far
 * larger than a frame payload, and enlarging every frame buffer would charge
 * the cost to every command on every board to serve the one command that needs
 * it. The difference is the header -- a certificate is longer than 255 bytes,
 * so the total is two bytes where the evidence frame's is one.
 *
 *   response  [page:1][total:2 little-endian][bytes:1..TFW_ALIAS_PAGE]
 *
 * A host reads total from page 0 and asks for ceil(total / TFW_ALIAS_PAGE)
 * pages. The pages are regenerated, not cached, so they are consistent only for
 * as long as no new nonce arrives -- which is the same contract ATTEST has.
 */
tfw_status_t tfw_alias_cmd(tfw_reader_t *r, tfw_writer_t *w)
{
    uint8_t          n = tfw_reader_remaining(r);
    uint8_t          buf[TFW_ALIAS_PAGE];
    uint8_t          page;
    uint8_t          got   = 0u;
    uint16_t         total = 0u;
    uint16_t         off;
    tfw_alias_parts_t p;
    tfw_status_t      st;

    if (n == TFW_ALIAS_NONCE_LEN) {
        const uint8_t *challenge = tfw_read_blob(r, TFW_ALIAS_NONCE_LEN);

        if (!challenge) {
            return TFW_ERR_BAD_ARGC;
        }
        st = mint(challenge);
        if (st != TFW_OK) {
            return st;
        }
        page = 0u;
    } else if (n == 1u) {
        page = tfw_read_u8(r);
        /* A page request with no certificate behind it would return bytes of a
         * document that was never minted. Refused instead. */
        if (!have_cert) {
            return TFW_ERR_BAD_ARGC;
        }
    } else {
        return TFW_ERR_BAD_ARGC;
    }

    /* Computed wide. A byte page times a byte page size overflows a uint8_t
     * long before the page count runs out, and the wrapped offset would land
     * inside the certificate and be served as though it had been asked for.
     * 255 * TFW_ALIAS_PAGE stays inside a uint16_t, so the bound below is the
     * only one needed and tfw_alias_cert applies it. */
    off = (uint16_t)((uint16_t)page * (uint16_t)TFW_ALIAS_PAGE);

    gather(&p);
    st = tfw_alias_cert(&p, off, buf, (uint8_t)sizeof buf, &total, &got);
    if (st != TFW_OK) {
        return st;
    }

    tfw_write_u8(w, page);
    tfw_write_u16(w, total);
    tfw_write_blob(w, buf, got);
    return TFW_OK;
}
