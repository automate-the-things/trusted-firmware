/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * A model of NXP's EdgeLock Enclave as the i.MX 95 M7 would reach it (SPEC row
 * `imx95`, docs/plans/1440.md slice 2), behind the register model's ELE MU
 * (test/model/imx95_model.c). It is the model of NXP's enclave, not of the
 * code under test: every word it reads or writes is written out here from
 * nxp-imx/imx-secure-enclave at the commit docs/reference/README.md pins, the
 * PSA_COMPLIANT layouts, and none is taken from src/hal/cortex-m/imx95/.
 *
 * It answers the session, key store, key management, KEY_GENERATE (one
 * volatile NIST P-256 key and one volatile HMAC key at a time), signature
 * generation, PUB_KEY_RECOVERY (the public key export), signature
 * verification, the MAC service and its one-go HMAC-SHA256, and GET_RANDOM.
 * The signing key is real P-256 on micro-ecc and stays in the model: only its
 * public half leaves. The HMAC key stays there whole. The model's own RNG, a
 * fixed stream, makes both keys. The enclave
 * reaches the caller's buffers by DMA; the model reaches them through the
 * regions a test maps, enclave address to host memory. A request it cannot
 * serve, an address no region covers among them, is answered with the
 * failure status, as the enclave would answer, and counted.
 */
#ifndef TFW_TEST_IMX95_ELE_MODEL_H
#define TFW_TEST_IMX95_ELE_MODEL_H

#include <stdint.h>

#include "imx95_model.h"

#define TFW_IMX95_ELE_MODEL_REGIONS 8u

struct tfw_imx95_ele_model {
    uint32_t session, store, mgmt, sgen, sver, mac;   /* open handles; 0 is closed */
    uint32_t key_id;                             /* the signing key held; 0 is none */
    uint8_t  priv[32];                           /* never leaves the model */
    uint8_t  pub[64];                            /* X||Y */
    uint32_t mac_key_id;                         /* the HMAC key held; 0 is none */
    uint32_t mac_usage;                          /* the usage it was generated with */
    uint8_t  mac_key[32];                        /* never leaves the model */
    uint32_t last[TFW_IMX95_MODEL_ELE_WORDS];    /* the last request, as sent */
    uint32_t last_len;
    uint32_t answered;                           /* requests answered with success */
    uint32_t refused;                            /* requests answered with failure */
    uint32_t random_bytes;                       /* bytes GET_RANDOM has written */
};

/* Forget every handle, the key and the regions; the RNG restarts. */
void tfw_imx95_ele_model_reset(void);

/* The enclave address `addr` is `len` bytes of host memory at `host`.
 * 0, or -1 when every region is taken. */
int tfw_imx95_ele_model_map(uint32_t addr, void *host, uint32_t len);

/* The register model's enclave callback: m->ele.enclave. It answers the
 * request in m->ele.req into m->ele.rsp and empties m->ele.req for the next. */
void tfw_imx95_ele_model_answer(struct tfw_imx95_model *m);

const struct tfw_imx95_ele_model *tfw_imx95_ele_model_get(void);

/* The HMAC-SHA256 the model answers the one-go MAC with, for a test to hold
 * to published vectors before it trusts the model's. */
void tfw_imx95_ele_model_hmac(const uint8_t *key, uint8_t key_len, const uint8_t *data,
                              uint16_t len, uint8_t out[32]);

#endif /* TFW_TEST_IMX95_ELE_MODEL_H */
