/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * tools/tfwsim/sim_file.h -- the file reader tfwsim's options share.
 */
#ifndef TFWSIM_SIM_FILE_H
#define TFWSIM_SIM_FILE_H

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The whole file, for the caller to free, or NULL with a message under the
 * name `tool`: it cannot be opened or read, or is longer than max bytes. */
static inline uint8_t *sim_read_file(const char *tool, const char *path, size_t max, size_t *len)
{
    FILE    *f = fopen(path, "rb");
    uint8_t *buf;
    size_t   cap = 4096u, n = 0u, got;

    if (!f) {
        fprintf(stderr, "%s: cannot open %s: %s\n", tool, path, strerror(errno));
        return NULL;
    }
    buf = malloc(cap);
    while (buf && n <= max && (got = fread(buf + n, 1u, cap - n, f)) > 0u) {
        n += got;
        if (n == cap) {
            uint8_t *bigger;

            cap *= 2u;
            bigger = realloc(buf, cap);
            if (!bigger) { free(buf); buf = NULL; }
            else         { buf = bigger; }
        }
    }
    if (buf && ferror(f)) { free(buf); buf = NULL; }
    (void)fclose(f);
    if (!buf) {
        fprintf(stderr, "%s: cannot read %s\n", tool, path);
        return NULL;
    }
    if (n > max) {
        fprintf(stderr, "%s: %s is longer than %zu bytes\n", tool, path, max);
        free(buf);
        return NULL;
    }
    *len = n;
    return buf;
}

#endif /* TFWSIM_SIM_FILE_H */
