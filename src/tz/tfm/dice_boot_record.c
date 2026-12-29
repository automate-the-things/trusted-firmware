/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The reader of TF-M's Initial Attestation token: dice_boot_record.h.
 *
 * A cursor is the bytes not read yet. Every length and count is held against
 * them before it is used, so no arithmetic on one can wrap, and only definite
 * lengths are taken, which is what TF-M writes. Nothing recurses.
 */
#include <string.h>
#include "psa/initial_attestation.h"
#include "dice_boot_record.h"
#include "../../core/secure_zero.h"

/* The service's shortest challenge, and its longest token as TF-M is built. */
#define CHALLENGE_LEN 32u
#define TOKEN_MAX     0x250u

/* CBOR's major types (RFC 8949, section 3.1). */
#define CBOR_UINT  0u
#define CBOR_NINT  1u
#define CBOR_BSTR  2u
#define CBOR_TSTR  3u
#define CBOR_ARRAY 4u
#define CBOR_MAP   5u
#define CBOR_TAG   6u

#define COSE_SIGN1_TAG   18u
#define COSE_SIGN1_ITEMS 4u

/* The software components' claim in TF-M's default token profile, PSA_IOT_1
 * (tfm_attest_iat_defs.h): -75006, which CBOR writes as the argument of a
 * negative integer. */
#define CLAIM_SW_COMPONENTS 75005u

/* The labels of a component, the same in every profile (RFC 9783). */
#define LABEL_TYPE          1u
#define LABEL_VALUE         2u
#define LABEL_DESC          6u

typedef struct {
    const uint8_t *p;
    size_t         left;
} cursor_t;

/* One component's three members; p is NULL until the member is read. */
typedef struct {
    cursor_t type;
    cursor_t value;
    cursor_t desc;
} component_t;

/* An item's head: its major type and its argument. 0 for none. */
static int head(cursor_t *c, unsigned *major, uint64_t *arg)
{
    unsigned info;
    size_t   n;

    if (c->left == 0u) {
        return 0;
    }
    *major = (unsigned)c->p[0] >> 5;
    info   = c->p[0] & 0x1Fu;
    c->p++;
    c->left--;
    if (info < 24u) {
        *arg = info;
        return 1;
    }
    if (info > 27u) {
        return 0;
    }
    n = (size_t)1u << (info - 24u);
    if (n > c->left) {
        return 0;
    }
    *arg = 0;
    for (size_t i = 0; i < n; i++) {
        *arg = *arg << 8 | c->p[i];
    }
    c->p += n;
    c->left -= n;
    return 1;
}

/* A head that must be of one major type. */
static int head_of(cursor_t *c, unsigned major, uint64_t *arg)
{
    unsigned got;

    return head(c, &got, arg) && got == major;
}

/* The next n bytes. */
static int take(cursor_t *c, uint64_t n, cursor_t *out)
{
    if (n > c->left) {
        return 0;
    }
    out->p    = c->p;
    out->left = (size_t)n;
    c->p += (size_t)n;
    c->left -= (size_t)n;
    return 1;
}

/* A byte or text string. */
static int string(cursor_t *c, unsigned major, cursor_t *out)
{
    uint64_t n;

    return head_of(c, major, &n) && take(c, n, out);
}

/* One value of any type. pending is the items still to read: each takes a
 * byte at least, so more of them than bytes left is a refusal. That is found
 * here, not at the token's end, so that the count stays small and cannot wrap. */
static int skip(cursor_t *c)
{
    uint64_t pending = 1;

    while (pending != 0u) {
        unsigned major;
        uint64_t arg;
        uint64_t items = 0;
        cursor_t body;

        if (pending > c->left || !head(c, &major, &arg)) {
            return 0;
        }
        pending--;
        if (major == CBOR_BSTR || major == CBOR_TSTR) {
            if (!take(c, arg, &body)) {
                return 0;
            }
        } else if (major == CBOR_ARRAY || major == CBOR_MAP) {
            if (arg > c->left) {
                return 0;
            }
            items = major == CBOR_MAP ? 2u * arg : arg;
        } else if (major == CBOR_TAG) {
            items = 1;
        }
        pending += items;
    }
    return 1;
}

/* A map's integer label: its sign is the major type, CBOR_UINT or CBOR_NINT. */
static int label(cursor_t *c, unsigned *major, uint64_t *out)
{
    return head(c, major, out) && *major <= CBOR_NINT;
}

static int is_text(const cursor_t *c, const char *s)
{
    return c->left == strlen(s) && memcmp(c->p, s, c->left) == 0;
}

/* One component's map. A member twice is refused. */
static int component(cursor_t *c, component_t *out)
{
    uint64_t n;

    memset(out, 0, sizeof *out);
    if (!head_of(c, CBOR_MAP, &n)) {
        return 0;
    }
    for (; n != 0u; n--) {
        uint64_t  name;
        unsigned  major;
        cursor_t *member = NULL;

        if (!label(c, &major, &name)) {
            return 0;
        }
        if (major != CBOR_UINT) {
            /* Every label wanted here is positive. */
        } else if (name == LABEL_TYPE) {
            member = &out->type;
        } else if (name == LABEL_VALUE) {
            member = &out->value;
        } else if (name == LABEL_DESC) {
            member = &out->desc;
        }
        if (member == NULL) {
            if (!skip(c)) {
                return 0;
            }
        } else if (member->p != NULL ||
                   !string(c, name == LABEL_VALUE ? CBOR_BSTR : CBOR_TSTR, member)) {
            return 0;
        }
    }
    return out->type.p != NULL && out->value.p != NULL && out->desc.p != NULL;
}

/* The array of components: both images, once each. */
static int components(cursor_t *c, cursor_t *secure, cursor_t *non_secure)
{
    uint64_t n;

    if (!head_of(c, CBOR_ARRAY, &n)) {
        return 0;
    }
    for (; n != 0u; n--) {
        component_t one;
        cursor_t   *image = NULL;

        if (!component(c, &one)) {
            return 0;
        }
        if (is_text(&one.type, TFW_DICE_BOOT_RECORD_S)) {
            image = secure;
        } else if (is_text(&one.type, TFW_DICE_BOOT_RECORD_NS)) {
            image = non_secure;
        }
        if (image == NULL) {
            continue;
        }
        if (image->p != NULL || one.value.left != TFW_DICE_BOOT_RECORD_VALUE_LEN ||
            !is_text(&one.desc, TFW_DICE_BOOT_RECORD_ALG)) {
            return 0;
        }
        *image = one.value;
    }
    return secure->p != NULL && non_secure->p != NULL;
}

/* The payload: one map, with the components' claim once. */
static int claims(cursor_t c, cursor_t *secure, cursor_t *non_secure)
{
    uint64_t n;
    int      found = 0;

    if (!head_of(&c, CBOR_MAP, &n)) {
        return 0;
    }
    for (; n != 0u; n--) {
        uint64_t name;
        unsigned major;

        if (!label(&c, &major, &name)) {
            return 0;
        }
        if (major != CBOR_NINT || name != CLAIM_SW_COMPONENTS) {
            if (!skip(&c)) {
                return 0;
            }
        } else if (found++ || !components(&c, secure, non_secure)) {
            return 0;
        }
    }
    return found && c.left == 0u;
}

tfw_status_t tfw_dice_boot_record_read(const uint8_t *token, size_t len, tfw_dice_boot_record_t *out)
{
    cursor_t c          = { token, len };
    cursor_t secure     = { NULL, 0 };
    cursor_t non_secure = { NULL, 0 };
    cursor_t protected_header;
    cursor_t payload;
    cursor_t signature;
    uint64_t arg;

    memset(out, 0, sizeof *out);
    if (!head_of(&c, CBOR_TAG, &arg) || arg != COSE_SIGN1_TAG ||
        !head_of(&c, CBOR_ARRAY, &arg) || arg != COSE_SIGN1_ITEMS ||
        !string(&c, CBOR_BSTR, &protected_header) ||
        !head_of(&c, CBOR_MAP, &arg)) {
        return TFW_ERR_BAD_STATE;
    }
    /* The unprotected header's labels and values. */
    for (; arg != 0u; arg--) {
        if (!skip(&c) || !skip(&c)) {
            return TFW_ERR_BAD_STATE;
        }
    }
    if (!string(&c, CBOR_BSTR, &payload) || !string(&c, CBOR_BSTR, &signature) || c.left != 0u ||
        !claims(payload, &secure, &non_secure)) {
        return TFW_ERR_BAD_STATE;
    }
    memcpy(out->secure, secure.p, sizeof out->secure);
    memcpy(out->non_secure, non_secure.p, sizeof out->non_secure);
    return TFW_OK;
}

void tfw_dice_boot_record_fw_hash(uint8_t out[TFW_DICE_BOOT_RECORD_VALUE_LEN])
{
    /* Fixed: the token is read here, never sent, so nothing asks it to be fresh. */
    static const uint8_t challenge[CHALLENGE_LEN] = { 0 };
    /* Static: the partition's stack is 0x1000 bytes (tfw_dice.yaml). */
    static uint8_t         token[TOKEN_MAX];
    tfw_dice_boot_record_t record;
    size_t                 len = 0;

    if (psa_initial_attest_get_token(challenge, sizeof challenge, token, sizeof token, &len) != PSA_SUCCESS ||
        len > sizeof token) {
        len = 0;
    }
    /* No token is refused as a truncated one is, and a refusal leaves zeros. */
    (void)tfw_dice_boot_record_read(token, len, &record);
    memcpy(out, record.non_secure, sizeof record.non_secure);
    tfw_secure_zero(token, sizeof token);
}
