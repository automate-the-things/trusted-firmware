/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE partition's PSA service (#608 slice 4, plan design item 3): the
 * one header the secure partition (src/tz/tfm/dice_partition.c) and the
 * non-secure client (slice 5) share. One service, numbered message types,
 * in-vectors and out-vectors of fixed sizes.
 *
 * The message set is the DICE core's operations the non-secure side may
 * call (src/tz/dice_core.h), one type each. None signs caller-chosen bytes
 * with the DeviceID key (ADR #15): ALIAS_SIGN signs with the alias key only;
 * ATTEST and CSR sign bytes the core builds from its own state and a nonce.
 * Init and clear are the partition's own, never a message.
 *
 * Vector rule, for every type: in-vector i carries exactly
 * TFW_DICE_PSA_<TYPE>_IN<i> bytes and no in-vector past the listed ones is
 * non-empty; out-vector i holds at least TFW_DICE_PSA_<TYPE>_OUT<i> bytes and
 * no out-vector past the listed ones is non-empty. A wrong in-vector count or
 * size answers PSA_ERROR_INVALID_ARGUMENT, an out-vector too small
 * PSA_ERROR_BUFFER_TOO_SMALL, any other type PSA_ERROR_NOT_SUPPORTED; each
 * writes nothing. Otherwise the reply status is the core's tfw_status_t
 * (TFW_OK is PSA_SUCCESS; a core refusal is its positive TFW_ERR_* value, a
 * service-specific status the PSA Firmware Framework permits), and the out-
 * vectors are written only on TFW_OK.
 *
 * Multi-byte integers in a vector are little-endian.
 */
#ifndef TFW_DICE_PSA_H
#define TFW_DICE_PSA_H

/* The service id the manifest (slice 4b) declares and the client calls. */
#define TFW_DICE_PSA_SID     0x00006080u
#define TFW_DICE_PSA_VERSION 1u

/* Message types: the psa_call type argument. 0 (PSA_IPC_CALL) and every
 * value not listed here are refused. */
#define TFW_DICE_PSA_DEVICEID_PUB 1
#define TFW_DICE_PSA_ALIAS_PUB    2
#define TFW_DICE_PSA_ALIAS_SIGN   3
#define TFW_DICE_PSA_ALIAS_CERT   4
#define TFW_DICE_PSA_ATTEST       5
#define TFW_DICE_PSA_CSR          6

/* DEVICEID_PUB: no in-vector; out0 the DeviceID public key X||Y. */
#define TFW_DICE_PSA_DEVICEID_PUB_OUT0 64u

/* ALIAS_PUB: no in-vector; out0 the alias public key X||Y. */
#define TFW_DICE_PSA_ALIAS_PUB_OUT0 64u

/* ALIAS_SIGN: in0 the SHA-256 digest; out0 the alias key's r||s. */
#define TFW_DICE_PSA_ALIAS_SIGN_IN0  32u
#define TFW_DICE_PSA_ALIAS_SIGN_OUT0 64u

/* ALIAS_CERT: in0 the 32-byte nonce; in1 the window: offset (2 bytes) then
 * cap (1 byte, the most bytes wanted); out0 the certificate's whole length
 * (2 bytes) then the bytes written (1 byte, <= cap); out1 the page, at least
 * cap bytes (cap at most TFW_DICE_PSA_PAGE_MAX). */
#define TFW_DICE_PSA_ALIAS_CERT_IN0  32u
#define TFW_DICE_PSA_ALIAS_CERT_IN1  3u
#define TFW_DICE_PSA_ALIAS_CERT_OUT0 3u
#define TFW_DICE_PSA_PAGE_MAX        255u

/* ATTEST: in0 the 16-byte challenge; out0 the 164-byte evidence frame. The
 * boot count and uptime are the partition's own, never the caller's. */
#define TFW_DICE_PSA_ATTEST_IN0  16u
#define TFW_DICE_PSA_ATTEST_OUT0 164u

/* CSR: in0 the 32-byte nonce; out0 the DeviceID key's r||s over the
 * CertificationRequestInfo the core builds. */
#define TFW_DICE_PSA_CSR_IN0  32u
#define TFW_DICE_PSA_CSR_OUT0 64u

#endif /* TFW_DICE_PSA_H */
