/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Host fake of the PSA Firmware Framework secure-partition API (#608 slice
 * 4): only the types and calls src/tz/tfm/dice_partition.c uses, and no more.
 * The values are the PSA FF-M 1.1 encodings; the TF-M build includes TF-M's
 * own psa/service.h instead of this file.
 *
 * A test posts one message (psa_fake_post), the partition takes it with
 * psa_get, reads its in-vectors with psa_read, writes its out-vectors with
 * psa_write and answers with psa_reply. psa_fake.c records every byte written
 * per out-vector and the reply. Anything TF-M would answer with a panic (a
 * read or write past a vector, a vector index out of range, a psa_get with no
 * message, a second reply) is counted as a violation instead.
 */
#ifndef TFW_TEST_MOCK_PSA_SERVICE_H
#define TFW_TEST_MOCK_PSA_SERVICE_H

#include <stddef.h>
#include <stdint.h>

typedef int32_t  psa_status_t;
typedef int32_t  psa_handle_t;
typedef uint32_t psa_signal_t;

#define PSA_SUCCESS                ((psa_status_t)0)
#define PSA_ERROR_PROGRAMMER_ERROR ((psa_status_t)-129)
#define PSA_ERROR_NOT_SUPPORTED    ((psa_status_t)-134)
#define PSA_ERROR_INVALID_ARGUMENT ((psa_status_t)-135)
#define PSA_ERROR_BUFFER_TOO_SMALL ((psa_status_t)-138)
#define PSA_ERROR_DOES_NOT_EXIST   ((psa_status_t)-140)

#define PSA_MAX_IOVEC 4u
#define PSA_IPC_CALL  0

typedef struct psa_msg_t {
    int32_t      type;
    psa_handle_t handle;
    int32_t      client_id;
    void        *rhandle;
    size_t       in_size[PSA_MAX_IOVEC];
    size_t       out_size[PSA_MAX_IOVEC];
} psa_msg_t;

psa_status_t psa_get(psa_signal_t signal, psa_msg_t *msg);
size_t psa_read(psa_handle_t msg_handle, uint32_t invec_idx, void *buffer,
                size_t num_bytes);
void psa_write(psa_handle_t msg_handle, uint32_t outvec_idx,
               const void *buffer, size_t num_bytes);
void psa_reply(psa_handle_t msg_handle, psa_status_t status);

/* ---- test controls --------------------------------------------------------- */

#define PSA_FAKE_OUT_MAX 512u  /* the most one out-vector holds in the fake */

/* One message as a client's psa_call would hand it over: in-vector i is
 * in[i] of in_size[i] bytes, out-vector i holds out_size[i] bytes
 * (<= PSA_FAKE_OUT_MAX). An unused vector has size 0. */
typedef struct {
    int32_t     type;
    const void *in[PSA_MAX_IOVEC];
    size_t      in_size[PSA_MAX_IOVEC];
    size_t      out_size[PSA_MAX_IOVEC];
} psa_fake_msg_t;

/* Forgets every message, write and reply. */
void psa_fake_service_reset(void);
/* Posts m as the one pending message; the previous record is forgotten. */
void psa_fake_post(const psa_fake_msg_t *m);
/* The bytes written to out-vector idx so far; *len their count. */
const uint8_t *psa_fake_written(uint32_t idx, size_t *len);
/* psa_write calls made, of any length. */
unsigned psa_fake_writes(void);
/* Replies made to the pending message; *status the last one's. */
unsigned psa_fake_replies(psa_status_t *status);
/* Calls TF-M would have answered with a panic. */
unsigned psa_fake_violations(void);

#endif /* TFW_TEST_MOCK_PSA_SERVICE_H */
