/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The vault trusted application's interface (#1389, SPEC row optee-vault-ta;
 * docs/optee-trustzone/README.md, "The vault trusted application"): its UUID,
 * command ids, parameter layouts, status codes, limits and version, as
 * literals, so a client without the GP headers (go-enclave #549) reads them as
 * they are. Ids extend and never renumber; an id the TA does not know answers
 * TEE_ERROR_NOT_SUPPORTED. test/unit/test_optee_vault_ta.c pins every value
 * here against optee/testdata/vault_vectors.h and the GP headers.
 *
 * The vault stores bytes and gives them back: it holds no key, does no key
 * operation and no attestation. An item lives in the TA's heap in secure-world
 * RAM only, never in REE FS or RPMB, and is lost at reboot.
 *
 * An item's lifecycle:
 *   store  STORE copies the bytes into the TA's heap, all or nothing, and
 *          answers a new handle. A store that does not fit the heap answers
 *          TEE_ERROR_OUT_OF_MEMORY and keeps nothing.
 *   open   the handle names the item from then on; the TA is one instance,
 *          kept alive across sessions, so any session may use the handle.
 *   use    FETCH copies the bytes out, as often as asked; it never removes them.
 *   close  WIPE zeroes the bytes, frees them and retires the handle; a FETCH
 *          or WIPE of it then answers TEE_ERROR_ITEM_NOT_FOUND. A reboot, or
 *          the end of the TA instance, drops every item.
 * A handle is never 0 and is never handed out twice while the TA instance
 * lives, a wiped one included.
 * The access model is open with the owner (docs/optee-trustzone/README.md,
 * open question 7); version 1 is not pinned by a consumer until it is answered.
 */
#ifndef TFW_VAULT_TA_H
#define TFW_VAULT_TA_H

/*
 * 5d6a0cd6-896f-4bf2-853c-320dfd1fd741, RFC 9562 version 4, as a TEE_UUID or
 * TEEC_UUID initialiser: timeLow, timeMid, timeHiAndVersion, clockSeqAndNode.
 * It never changes; an incompatible TA takes a new one.
 */
#define TFW_VAULT_TA_UUID                                                     \
    { 0x5d6a0cd6u, 0x896fu, 0x4bf2u,                                          \
      { 0x85u, 0x3cu, 0x32u, 0x0du, 0xfdu, 0x1fu, 0xd7u, 0x41u } }

/*
 * The command ids. 0x00000000 is reserved and never assigned. Any id not
 * below answers TEE_ERROR_NOT_SUPPORTED.
 */
#define TFW_VAULT_TA_CMD_GET_INFO 0x00000001u
#define TFW_VAULT_TA_CMD_STORE    0x00000002u
#define TFW_VAULT_TA_CMD_FETCH    0x00000003u
#define TFW_VAULT_TA_CMD_WIPE     0x00000004u

/*
 * Each command's parameter types, TEE_PARAM_TYPES(p0, p1, p2, p3) as a literal
 * (a 4-bit type per parameter, parameter 0 lowest). A command called with any
 * other types answers TEE_ERROR_BAD_PARAMETERS and touches nothing. Opening a
 * session takes no parameter (TEE_PARAM_TYPE_NONE x4); any other is refused
 * with TEE_ERROR_BAD_PARAMETERS.
 */
/* GET_INFO: 0 VALUE_OUTPUT (a version, b flags); 1-3 NONE */
#define TFW_VAULT_TA_PT_GET_INFO 0x00000002u
/* STORE: 0 MEMREF_INPUT (the bytes); 1 VALUE_OUTPUT (a handle, b 0); 2-3 NONE */
#define TFW_VAULT_TA_PT_STORE    0x00000025u
/*
 * FETCH: 0 VALUE_INPUT (a handle, b ignored); 1 MEMREF_OUTPUT (the bytes); 2-3
 * NONE. The output's size becomes the item's length. A buffer shorter than the
 * item answers TEE_ERROR_SHORT_BUFFER with that size set and nothing copied.
 */
#define TFW_VAULT_TA_PT_FETCH    0x00000061u
/* WIPE: 0 VALUE_INPUT (a handle, b ignored); 1-3 NONE */
#define TFW_VAULT_TA_PT_WIPE     0x00000001u

/* GET_INFO's answer: the interface version in value.a, flags (reserved) in value.b. */
#define TFW_VAULT_TA_INTERFACE_VERSION 1u
#define TFW_VAULT_TA_INFO_FLAGS        0u

/*
 * STORE's bounds on an item, in bytes: outside them it answers
 * TEE_ERROR_BAD_PARAMETERS. How many items fit is the TA's heap, set at build
 * time (TA_DATA_SIZE), not a count.
 */
#define TFW_VAULT_TA_ITEM_MIN 1u
#define TFW_VAULT_TA_ITEM_MAX 4096u

/* A handle is a nonzero 32-bit value in value.a; 0 is never a handle. */
#define TFW_VAULT_TA_HANDLE_NONE 0x00000000u

/*
 * The status codes the TA answers, GP TEE_Result values:
 *   SUCCESS         the command did what it says.
 *   BAD_PARAMETERS  wrong parameter types, a missing buffer, an item size
 *                   outside ITEM_MIN..ITEM_MAX, or handle 0.
 *   ITEM_NOT_FOUND  FETCH or WIPE of a handle never handed out, or wiped.
 *   OUT_OF_MEMORY   STORE that does not fit the heap, or after the last handle
 *                   (0xFFFFFFFF) is spent; nothing is kept.
 *   SHORT_BUFFER    FETCH into a buffer shorter than the item; the output's
 *                   size says how long it must be.
 *   NOT_SUPPORTED   a command id not listed above.
 */
#define TFW_VAULT_TA_SUCCESS        0x00000000u
#define TFW_VAULT_TA_BAD_PARAMETERS 0xFFFF0006u
#define TFW_VAULT_TA_ITEM_NOT_FOUND 0xFFFF0008u
#define TFW_VAULT_TA_NOT_SUPPORTED  0xFFFF000Au
#define TFW_VAULT_TA_OUT_OF_MEMORY  0xFFFF000Cu
#define TFW_VAULT_TA_SHORT_BUFFER   0xFFFF0010u

#endif /* TFW_VAULT_TA_H */
