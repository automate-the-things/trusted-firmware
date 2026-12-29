/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* The net-bridge mode's loopback socket: see boot_harness_bridge.h. Loopback
 * only: the address is fixed here, the caller names the port. */
#define _POSIX_C_SOURCE 200809L
#include "boot_harness_bridge.h"

#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static FILE  *trace_f;
static int    trace_on = -1;
static double trace_t0;

static double wall_s(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static FILE *trace_file(void)
{
    if (trace_on < 0) {
        const char *path = getenv("TFW_SIMAVR_BRIDGE_TRACE");

        trace_on = 0;
        if (path && *path) {
            trace_f = fopen(path, "w");
            if (trace_f) {
                trace_on = 1;
                trace_t0 = wall_s();
            }
        }
    }
    return trace_on ? trace_f : NULL;
}

void tfw_bridge_trace(char dir, double sim_s, const uint8_t *b, size_t n)
{
    FILE *f = trace_file();

    if (!f) {
        return;
    }
    fprintf(f, "%c sim=%.6f wall=%.3f n=%zu ", dir, sim_s, wall_s() - trace_t0, n);
    for (size_t i = 0; i < n; i++) {
        fprintf(f, "%02x", (unsigned)b[i]);
    }
    fputc('\n', f);
    fflush(f);
}

void tfw_bridge_trace_note(double sim_s, const char *what)
{
    FILE *f = trace_file();

    if (!f) {
        return;
    }
    fprintf(f, "# sim=%.6f wall=%.3f %s\n", sim_s, wall_s() - trace_t0, what);
    fflush(f);
}

int tfw_bridge_connect(uint16_t port, unsigned wait_s)
{
    struct sockaddr_in sa;
    time_t until = time(NULL) + (time_t)wait_s;

    memset(&sa, 0, sizeof sa);
    sa.sin_family      = AF_INET;
    sa.sin_port        = htons(port);
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (;;) {
        int fd = socket(AF_INET, SOCK_STREAM, 0);

        if (fd < 0) {
            return -1;
        }
        if (connect(fd, (const struct sockaddr *)&sa, (socklen_t)sizeof sa) == 0) {
            return fd;
        }
        close(fd);
        if (time(NULL) >= until) {
            return -1;
        }
        sleep(1u);
    }
}

int tfw_bridge_write(int fd, const uint8_t *b, size_t n)
{
    while (n > 0u) {
        ssize_t w = send(fd, b, n, MSG_NOSIGNAL);

        if (w < 0 && errno == EINTR) {
            continue;
        }
        if (w <= 0) {
            return -1;
        }
        b += w;
        n -= (size_t)w;
    }
    return 0;
}

long tfw_bridge_read(int fd, uint8_t *b, size_t cap)
{
    struct pollfd p;
    ssize_t       r;

    if (cap == 0u) {
        return 0;
    }
    p.fd      = fd;
    p.events  = POLLIN;
    p.revents = 0;
    r         = poll(&p, 1u, 0);
    if (r < 0) {
        return errno == EINTR ? 0 : TFW_BRIDGE_ERR;
    }
    if (r == 0) {
        return 0;
    }
    if (p.revents & POLLNVAL) {
        return TFW_BRIDGE_ERR;
    }
    r = recv(fd, b, cap, 0);
    if (r > 0) {
        return (long)r;
    }
    if (r == 0) {
        return TFW_BRIDGE_EOF;
    }
    if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
        return 0;
    }
    return TFW_BRIDGE_ERR;
}

void tfw_bridge_close(int fd)
{
    if (fd >= 0) {
        shutdown(fd, SHUT_RDWR);
        close(fd);
    }
}
