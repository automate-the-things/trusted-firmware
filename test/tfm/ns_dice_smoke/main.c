/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE partition's non-secure smoke image (#608 slice 9a): built against
 * the api_ns tree a TF-M build exports (no tf-m-tests), booted by BL2 after
 * the secure image on QEMU mps2-an521 (scripts/tfm-qemu-run.sh). It calls the
 * partition's service twice through psa_call, DEVICEID_PUB and ATTEST, prints
 * the ATTEST frame as a "tfw-dice-smoke: ATTEST <hex>" line, then one "tfw-dice-smoke: PASS" or "tfw-dice-smoke: FAIL <step>" line on the
 * UART and halts.
 *
 * The expected DeviceID key, the ATTEST challenge and the frame's head and
 * AlgID come from the header make tfm-smoke-expected generates on the host from the partition's own
 * development inputs (test/tfm/ns_dice_smoke/expected_key.c); the secure
 * image is a development build (scripts/tfm-build.sh --dev-inputs).
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "psa/client.h"
#include "psa_manifest/sid.h"
#include "tfm_ns_interface.h"
#include "uart_stdout.h"
#include "tfw/dice_psa.h"
#include "tfw_dice_smoke_expected.h"

/* The manifest's SID (src/tz/tfm/tfw_dice.yaml), as TF-M generated it, is the
 * one the shared header names. */
_Static_assert(TFW_DICE_SERVICE_SID == TFW_DICE_PSA_SID, "the manifest's SID is TFW_DICE_PSA_SID");

/* A bare-metal non-secure side calls the secure veneer directly; a definition
 * the api_ns tree brings takes its place. */
__attribute__((weak)) int32_t tfm_ns_interface_dispatch(veneer_fn fn, uint32_t arg0, uint32_t arg1,
                                                        uint32_t arg2, uint32_t arg3)
{
    return fn(arg0, arg1, arg2, arg3);
}

static const uint8_t want_pub[TFW_DICE_PSA_DEVICEID_PUB_OUT0] = TFW_DICE_SMOKE_DEVICEID_PUB;
static const uint8_t want_challenge[TFW_DICE_PSA_ATTEST_IN0] = TFW_DICE_SMOKE_CHALLENGE;
static const uint8_t want_head[TFW_DICE_SMOKE_ATTEST_HEAD_LEN] = TFW_DICE_SMOKE_ATTEST_HEAD;

/* include/tfw/protocol.h's frame: ...[UptimeMs:4][AlgID:1][Signature:64]
 * [Reserved:26]. */
#define ATTEST_OFF_ALG      73u
#define ATTEST_OFF_RESERVED 138u
_Static_assert(TFW_DICE_SMOKE_ATTEST_HEAD_LEN <= ATTEST_OFF_ALG, "the head ends before the AlgID");

static const char *smoke(void)
{
    /* Static: the platform's non-secure stack (NS_STACK_SIZE) is 0x1e0
     * bytes on an521, too small for these beside psa_call's and printf's
     * frames; an overflow faults on the next exception entry. */
    static uint8_t pub[TFW_DICE_PSA_DEVICEID_PUB_OUT0];
    static uint8_t challenge[TFW_DICE_PSA_ATTEST_IN0];
    static uint8_t frame[TFW_DICE_PSA_ATTEST_OUT0];
    psa_status_t   st;

    {
        psa_outvec out[] = { { pub, sizeof pub } };

        memset(pub, 0, sizeof pub);
        st = psa_call(TFW_DICE_SERVICE_HANDLE, TFW_DICE_PSA_DEVICEID_PUB, NULL, 0, out, 1);
        if (st != PSA_SUCCESS) {
            printf("tfw-dice-smoke: DEVICEID_PUB status %ld\r\n", (long)st);
            return "deviceid_pub";
        }
        if (memcmp(pub, want_pub, sizeof pub) != 0) {
            return "deviceid_pub_value";
        }
    }
    {
        psa_invec  in[]  = { { challenge, sizeof challenge } };
        psa_outvec out[] = { { frame, sizeof frame } };
        uint8_t    tail  = 0;

        memcpy(challenge, want_challenge, sizeof challenge);
        memset(frame, 0, sizeof frame);
        st = psa_call(TFW_DICE_SERVICE_HANDLE, TFW_DICE_PSA_ATTEST, in, 1, out, 1);
        if (st != PSA_SUCCESS) {
            printf("tfw-dice-smoke: ATTEST status %ld\r\n", (long)st);
            return "attest";
        }
        /* Version, the challenge, the UEID and the firmware hash are the
         * host's for the same inputs; the AlgID names the soft DeviceID
         * root; the reserved tail is zero. */
        if (memcmp(frame, want_head, sizeof want_head) != 0) {
            return "attest_head";
        }
        if (frame[ATTEST_OFF_ALG] != TFW_DICE_SMOKE_ATTEST_ALG) {
            return "attest_alg";
        }
        for (unsigned i = ATTEST_OFF_RESERVED; i < sizeof frame; i++) {
            tail |= frame[i];
        }
        if (tail != 0) {
            return "attest_reserved";
        }
        /* The signature over the bytes before the AlgID is checked against
         * the DeviceID key on the host (scripts/tfm-smoke-attest-check.py),
         * from this line. */
        printf("tfw-dice-smoke: ATTEST ");
        for (unsigned i = 0; i < sizeof frame; i++) {
            printf("%02x", frame[i]);
        }
        printf("\r\n");
    }
    return NULL;
}

int main(void)
{
    const char *failed;

    stdio_init();
    failed = smoke();
    if (failed == NULL) {
        printf("tfw-dice-smoke: PASS\r\n");
    } else {
        printf("tfw-dice-smoke: FAIL %s\r\n", failed);
    }
    /* Halt; scripts/tfm-qemu-run.sh stops QEMU at the line above. */
    for (;;) {
    }
}
