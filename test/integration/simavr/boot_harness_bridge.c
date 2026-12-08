/* The net-bridge mode's loopback socket: see boot_harness_bridge.h. Loopback
 * only: the address is fixed here, the caller names the port. */
#define _POSIX_C_SOURCE 200809L
#include "boot_harness_bridge.h"

#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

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

    p.fd      = fd;
    p.events  = POLLIN;
    p.revents = 0;
    if (poll(&p, 1u, 0) <= 0) {
        return 0;
    }
    r = recv(fd, b, cap, 0);
    if (r < 0 && (errno == EINTR || errno == EAGAIN)) {
        return 0;
    }
    return r > 0 ? (long)r : -1;
}

void tfw_bridge_close(int fd)
{
    if (fd >= 0) {
        shutdown(fd, SHUT_RDWR);
        close(fd);
    }
}
