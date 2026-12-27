/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The host's TEE: test/mock/gp_bridge.c implements the TEE Client API calls
 * tfw-ta-check makes by calling the TA's entry points directly, and the
 * Internal Core API's TEE_GenerateRandom the TA calls. The knobs below make it
 * answer what a broken TEE or TA would, so every path of the check is taken.
 */
#ifndef TFW_GP_BRIDGE_H
#define TFW_GP_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

struct tfw_gp_mock {
    uint32_t init_result;  /* TEEC_InitializeContext answers this */
    uint32_t open_result;  /* nonzero: TEEC_OpenSession answers this, origin TEE */
    int open_always;       /* nonzero: an open the TA refused succeeds anyway */
    int force;             /* nonzero: an invoke of force_cmd answers force_rc */
    uint32_t force_cmd;
    uint32_t force_rc;
    uint32_t force_origin;
    uint32_t value_a_xor;  /* xored into param 0's value.a after the TA answers */
    int stuck_random;      /* TEE_GenerateRandom writes zeros */
    uint32_t skip_cmds;    /* bit n set: command n answers success without the TA, outputs untouched */
    int contexts;          /* contexts initialised and not yet finalised */
    int sessions;          /* sessions opened and not yet closed */
    size_t random_bytes;   /* bytes TEE_GenerateRandom has written */
    /*
     * The TA under test. uuid NULL: the first TA (TFW_TA_UUID), opened with
     * TEEC_LOGIN_PUBLIC only, an instance per session. uuid set: the TA with
     * that TEEC_UUID, opened with any login, which the bridge reports with
     * client as the session's gpd.client.identity.
     */
    const void *uuid;      /* a TEEC_UUID, or NULL */
    int single_instance;   /* one instance for every session, kept alive after the last close */
    int instances;         /* instances created and not yet destroyed */
    uint8_t client[16];    /* the next session's client UUID, timeLow first, big-endian */
};

extern struct tfw_gp_mock tfw_gp_mock;

/* Every knob off, every count zero, the random stream from its start. */
void tfw_gp_mock_reset(void);

/* The instance ends, as at a reboot: TA_DestroyEntryPoint if one is live. */
void tfw_gp_instance_end(void);

#endif /* TFW_GP_BRIDGE_H */
