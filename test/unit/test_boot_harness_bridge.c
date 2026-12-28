/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* The simavr net-bridge's loopback socket (#55): a read takes no more than the
 * caller's room (the W5100's free receive space) and leaves the rest queued in
 * TCP, and an orderly close reads differently from a reset, so the harness
 * never reports a failed transfer as a clean close. */
#define _POSIX_C_SOURCE 200809L
#include "unity.h"
#include "boot_harness_bridge.h"

#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int lfd = -1, cfd = -1, sfd = -1;

/* A listener on an ephemeral loopback port, the bridge's client connected to
 * it, and the accepted server side. */
static void pair_up(void)
{
    struct sockaddr_in sa;
    socklen_t          len = (socklen_t)sizeof sa;

    memset(&sa, 0, sizeof sa);
    sa.sin_family      = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    lfd                = socket(AF_INET, SOCK_STREAM, 0);
    TEST_ASSERT_TRUE(lfd >= 0);
    TEST_ASSERT_EQUAL_INT(0, bind(lfd, (const struct sockaddr *)&sa, len));
    TEST_ASSERT_EQUAL_INT(0, listen(lfd, 1));
    TEST_ASSERT_EQUAL_INT(0, getsockname(lfd, (struct sockaddr *)&sa, &len));
    cfd = tfw_bridge_connect(ntohs(sa.sin_port), 1u);
    TEST_ASSERT_TRUE(cfd >= 0);
    sfd = accept(lfd, NULL, NULL);
    TEST_ASSERT_TRUE(sfd >= 0);
}

/* Wait until the client side has something to read (or a close to report). */
static void wait_readable(void)
{
    struct pollfd p = { cfd, POLLIN, 0 };

    TEST_ASSERT_EQUAL_INT(1, poll(&p, 1u, 2000));
}

void setUp(void)
{
    pair_up();
}

void tearDown(void)
{
    tfw_bridge_close(cfd);
    if (sfd >= 0) {
        close(sfd);
    }
    close(lfd);
    lfd = cfd = sfd = -1;
}

static void test_a_read_takes_no_more_than_the_room_and_leaves_the_rest_queued(void)
{
    uint8_t out[300], in[300];
    long    r, got = 0;

    for (unsigned i = 0u; i < sizeof out; i++) {
        out[i] = (uint8_t)(i * 7u + 1u);
    }
    TEST_ASSERT_EQUAL_INT(0, tfw_bridge_write(sfd, out, sizeof out));
    wait_readable();
    TEST_ASSERT_EQUAL_INT32(0, tfw_bridge_read(cfd, in, 0u));        /* no room: nothing */
    r = tfw_bridge_read(cfd, in, 10u);
    TEST_ASSERT_EQUAL_INT32(10, r);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(out, in, 10);
    got = r;
    while (got < (long)sizeof out) {
        wait_readable();
        r = tfw_bridge_read(cfd, in + got, sizeof in - (size_t)got);
        TEST_ASSERT_TRUE(r > 0);
        got += r;
    }
    TEST_ASSERT_EQUAL_UINT8_ARRAY(out, in, sizeof out);             /* nothing lost */
}

static void test_an_orderly_close_reads_eof(void)
{
    uint8_t b[8];

    close(sfd);
    sfd = -1;
    wait_readable();
    TEST_ASSERT_EQUAL_INT32(TFW_BRIDGE_EOF, tfw_bridge_read(cfd, b, sizeof b));
}

/* SO_LINGER 0 turns the listener's close into a reset: ECONNRESET is a failed
 * transfer, not the clean close the harness may report as a pass. */
static void test_a_reset_reads_as_an_error_not_a_close(void)
{
    struct linger lg = { 1, 0 };
    uint8_t       b[8];

    TEST_ASSERT_EQUAL_INT(0, setsockopt(sfd, SOL_SOCKET, SO_LINGER, &lg, (socklen_t)sizeof lg));
    close(sfd);
    sfd = -1;
    wait_readable();
    TEST_ASSERT_EQUAL_INT32(TFW_BRIDGE_ERR, tfw_bridge_read(cfd, b, sizeof b));
}

static void test_a_bad_socket_reads_as_an_error(void)
{
    uint8_t b[8];

    TEST_ASSERT_EQUAL_INT32(TFW_BRIDGE_ERR, tfw_bridge_read(1000000, b, sizeof b));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_read_takes_no_more_than_the_room_and_leaves_the_rest_queued);
    RUN_TEST(test_an_orderly_close_reads_eof);
    RUN_TEST(test_a_reset_reads_as_an_error_not_a_close);
    RUN_TEST(test_a_bad_socket_reads_as_an_error);
    return UNITY_END();
}
