/**
 * @file test_otelnet_socket.c
 * @brief The socket port over loopback, in one process: OpenTelnet's server role on accepted
 *        connections and its client role on connected ones. Data both ways, the peer's
 *        close, waiting (at once while input is decoded, a timeout otherwise), the connect
 *        timeout, a write after the peer closed (no SIGPIPE), the send deadline against a
 *        peer that never reads, several connections at once, turning clients away, a
 *        Synch's DM sent as urgent data, and sockets no started program inherits. The Python
 *        ports' tests (test_port_cpython.py, test_port_mp.py) have the same cases
 *        (MicroPython's unix port has no urgent data, and starts no programs).
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "harness.h"
#include "otelnet_socket.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/socket.h>
#include <time.h>
#endif

#define PAIRS   3U
#define GOT_MAX 1024U
#define BIG     65536U

/** One connection over loopback: OpenTelnet's server on the accepted end, its client on the
 *  connecting end, and what each has read. */
typedef struct {
  otelnet_socket_conn_t sconn;
  otelnet_socket_conn_t cconn;
  otelnet_server_t srv;
  otelnet_client_t cli;
  otelnet_naws_t naws;
  uint8_t s_rx[256];
  uint8_t s_sb[64];
  otelnet_slot_t s_slots[8];
  uint8_t c_rx[256];
  uint8_t c_sb[64];
  otelnet_slot_t c_slots[8];
  char events[256];   /* the server's window events and warnings */
  uint8_t s_got[GOT_MAX];
  size_t s_len;
  bool s_ended;
  uint8_t c_got[GOT_MAX];
  size_t c_len;
  bool c_ended;
} pair_t;

static pair_t s_pairs[PAIRS];
static otelnet_socket_conn_t s_listener;
static uint16_t s_port;
static uint8_t s_big[BIG];

/*=======================================================================================
 * Helpers
 *=======================================================================================*/

static uint64_t now_ms(void) {
#if defined(_WIN32)
  uint64_t now = (uint64_t)GetTickCount64();
#else
  struct timespec ts;
  uint64_t now;

  (void)clock_gettime(CLOCK_MONOTONIC, &ts);
  now = ((uint64_t)ts.tv_sec * 1000U) + ((uint64_t)ts.tv_nsec / 1000000U);
#endif

  return now;
}

static void sleep_ms(uint32_t ms) {
#if defined(_WIN32)
  Sleep((DWORD)ms);
#else
  struct timespec ts;

  ts.tv_sec = (time_t)(ms / 1000U);
  ts.tv_nsec = (long)((ms % 1000U) * 1000000U);
  (void)nanosleep(&ts, NULL);
#endif
}

/** The server's handler: records each window size it hears, and each warning. */
static void record_window(otelnet_t *t, const otelnet_event_t *ev, void *ctx) {
  pair_t *p = (pair_t *)ctx;
  size_t used = strlen(p->events);

  (void)t;
  if (ev->type == OTELNET_EV_WINDOW) {
    (void)snprintf(&p->events[used], sizeof(p->events) - used, "W%ux%u;",
                   (unsigned)ev->window.width, (unsigned)ev->window.height);
  } else if (ev->type == OTELNET_EV_WARNING) {
    (void)snprintf(&p->events[used], sizeof(p->events) - used, "warning %u;",
                   (unsigned)ev->warning.code);
  }
}

/** One byte straight on @p conn's socket, past OpenTelnet: @p flags MSG_OOB sends it as TCP
 *  urgent data. */
static bool raw_send(const otelnet_socket_conn_t *conn, uint8_t byte, int flags) {
#if defined(_WIN32)
  return send((SOCKET)conn->fd, (const char *)&byte, 1, flags) == 1;
#else
  return send(conn->fd, &byte, 1U, flags) == 1;
#endif
}

/** Whether a program this process starts would get @p conn's socket. */
static bool inherited(const otelnet_socket_conn_t *conn) {
#if defined(_WIN32)
  DWORD flags = 0U;

  return (GetHandleInformation((HANDLE)conn->fd, &flags) == 0) ||
         ((flags & HANDLE_FLAG_INHERIT) != 0U);
#else
  int flags = fcntl(conn->fd, F_GETFD);

  return (flags < 0) || ((flags & FD_CLOEXEC) == 0);
#endif
}

/** Leave urgent data out of @p conn's stream (@p inline_ false), as sockets do by default. */
static bool set_oob_inline(const otelnet_socket_conn_t *conn, bool inline_) {
#if defined(_WIN32)
  BOOL on = inline_ ? TRUE : FALSE;

  return setsockopt((SOCKET)conn->fd, SOL_SOCKET, SO_OOBINLINE, (const char *)&on,
                    (int)sizeof(on)) == 0;
#else
  int on = inline_ ? 1 : 0;

  return setsockopt(conn->fd, SOL_SOCKET, SO_OOBINLINE, &on, (socklen_t)sizeof(on)) == 0;
#endif
}

/** Connect a client to the listener and accept it: both ends get their role; the client
 *  reports the window @p width x 24. */
static bool pair_open(pair_t *p, uint16_t width) {
  otelnet_io_t io;
  otelnet_mem_t smem = {p->s_rx, sizeof(p->s_rx), p->s_sb, sizeof(p->s_sb), p->s_slots, 8U};
  otelnet_mem_t cmem = {p->c_rx, sizeof(p->c_rx), p->c_sb, sizeof(p->c_sb), p->c_slots, 8U};
  bool ok;

  (void)memset(p->events, 0, sizeof(p->events));
  p->s_len = 0U;
  p->c_len = 0U;
  p->s_ended = false;
  p->c_ended = false;
  ok = (otelnet_socket_connect(&p->cconn, "127.0.0.1", s_port, 2000U) == OTELNET_OK) &&
       (otelnet_socket_accept(&s_listener, 2000U, &p->sconn) == 1);
  if (ok) {
    otelnet_socket_attach(&p->sconn, &p->srv.t, &io);
    ok = (otelnet_server_init(&p->srv, &io, &smem) == OTELNET_OK);
    otelnet_set_handler(&p->srv.t, record_window, p);
    otelnet_socket_attach(&p->cconn, &p->cli.t, &io);
    ok = ok && (otelnet_client_init(&p->cli, &io, &cmem) == OTELNET_OK) &&
         (otelnet_use(&p->cli.t, &otelnet_opt_naws, &p->naws, OTELNET_POLICY_LOCAL) ==
          OTELNET_OK) &&
         (otelnet_client_set_window(&p->cli, width, 24U) == OTELNET_OK) &&
         (otelnet_server_negotiate(&p->srv) == OTELNET_OK) &&
         (otelnet_client_negotiate(&p->cli) == OTELNET_OK);
  }

  return ok;
}

static void pair_close(pair_t *p) {
  otelnet_socket_close(&p->sconn);
  otelnet_socket_close(&p->cconn);
}

/** Read what one end has received. */
static void side_drain(otelnet_t *t, const otelnet_socket_conn_t *conn, uint8_t *got,
                       size_t *len, bool *ended) {
  if (conn->fd != OTELNET_SOCKET_INVALID && !*ended) {
    int32_t a = otelnet_available(t);

    while (a == 1) {
      int32_t b = otelnet_read(t);

      if (*len < GOT_MAX) {
        got[*len] = (uint8_t)b;
        (*len)++;
      }
      a = otelnet_available(t);
    }
    if (a < 0) {
      *ended = true;
    }
  }
}

/** Read both ends until the server has @p s_want bytes and the client @p c_want, or
 *  @p timeout_ms has passed. */
static void pump(pair_t *p, size_t s_want, size_t c_want, uint32_t timeout_ms) {
  uint64_t end = now_ms() + timeout_ms;
  bool done = false;

  while (!done) {
    side_drain(&p->srv.t, &p->sconn, p->s_got, &p->s_len, &p->s_ended);
    side_drain(&p->cli.t, &p->cconn, p->c_got, &p->c_len, &p->c_ended);
    done = ((p->s_len >= s_want) && (p->c_len >= c_want)) || (now_ms() >= end);
    if (!done) {
      sleep_ms(2U);
    }
  }
}

/** Read both ends for @p ms: the negotiation (and anything else in flight) completes. */
static void settle(pair_t *p, uint32_t ms) {
  pump(p, GOT_MAX + 1U, GOT_MAX + 1U, ms);
}

static bool got_is(const uint8_t *got, size_t len, const char *want) {
  return (len == strlen(want)) && (memcmp(got, want, len) == 0);
}

/*=======================================================================================
 * Tests
 *=======================================================================================*/

static void test_socket_data_both_ways(void) {
  pair_t *p = &s_pairs[0];
  static const uint8_t reply[] = {'w', 'o', 'r', 'l', 'd', '\r', '\n'};

  TEST_START("socket_data_both_ways");
  ASSERT(pair_open(p, 80U));
  ASSERT_EQ(otelnet_client_send_line(&p->cli, (const uint8_t *)"hello", 5U), OTELNET_OK);
  ASSERT_EQ(otelnet_write(&p->srv.t, reply, sizeof(reply)), (int32_t)sizeof(reply));
  pump(p, 7U, 7U, 2000U);
  ASSERT(got_is(p->s_got, p->s_len, "hello\r\n"));
  ASSERT(got_is(p->c_got, p->c_len, "world\r\n"));
  /* The negotiation went over the sockets too: the client's window reached the server
   * (after the line, which the client sent before it heard DO NAWS). */
  settle(p, 200U);
  ASSERT(strcmp(p->events, "W80x24;") == 0);
  pair_close(p);
}

static void test_socket_peer_close_ends_the_input(void) {
  pair_t *p = &s_pairs[0];

  TEST_START("socket_peer_close_ends_the_input");
  ASSERT(pair_open(p, 80U));
  /* Nothing left unread at the client: a close with unread input is a reset, which would
   * discard what the server hasn't read yet. */
  settle(p, 200U);
  ASSERT_EQ(otelnet_write(&p->cli.t, (const uint8_t *)"bye", 3U), 3);
  otelnet_socket_close(&p->cconn);
  /* What the client sent before it closed is read, then the end is reported. */
  pump(p, 1000U, 0U, 2000U);
  ASSERT(got_is(p->s_got, p->s_len, "bye"));
  ASSERT(p->s_ended);
  ASSERT_EQ(otelnet_available(&p->srv.t), OTELNET_ERR);
  pair_close(p);
}

static void test_socket_wait_pending_and_timeout(void) {
  pair_t *p = &s_pairs[0];
  uint64_t start;

  TEST_START("socket_wait_pending_and_timeout");
  ASSERT(pair_open(p, 80U));
  settle(p, 200U); /* the negotiation, then nothing */
  start = now_ms();
  ASSERT_EQ(otelnet_socket_wait(&p->sconn, 200U), 0);
  ASSERT(now_ms() - start >= 150U);
  ASSERT_EQ(otelnet_write(&p->cli.t, (const uint8_t *)"ab", 2U), 2);
  ASSERT_EQ(otelnet_socket_wait(&p->sconn, 2000U), 1);
  ASSERT_EQ(otelnet_available(&p->srv.t), 1); /* 'a' found, not taken */
  start = now_ms();
  ASSERT_EQ(otelnet_socket_wait(&p->sconn, 5000U), 1); /* at once: input is decoded */
  ASSERT(now_ms() - start < 100U);
  ASSERT_EQ(otelnet_read(&p->srv.t), 'a');
  ASSERT_EQ(otelnet_available(&p->srv.t), 1);
  ASSERT_EQ(otelnet_read(&p->srv.t), 'b');
  ASSERT_EQ(otelnet_available(&p->srv.t), 0);
  ASSERT_EQ(otelnet_socket_wait(&p->sconn, 100U), 0);
  pair_close(p);
}

static void test_socket_connect_timeout(void) {
  otelnet_socket_conn_t conn;
  otelnet_socket_conn_t closed;
  uint16_t closed_port;
  uint64_t start;

  TEST_START("socket_connect_timeout");
  /* TEST-NET-1 (RFC 5737) answers nothing: the timeout ends the attempt. */
  start = now_ms();
  ASSERT_EQ(otelnet_socket_connect(&conn, "192.0.2.1", 9U, 300U), OTELNET_ERR);
  ASSERT(now_ms() - start < 1500U);
  ASSERT(conn.fd == OTELNET_SOCKET_INVALID);
  /* A port nobody listens on. */
  ASSERT_EQ(otelnet_socket_listen(&closed, 0U, 1), OTELNET_OK);
  closed_port = otelnet_socket_port(&closed);
  ASSERT(closed_port != 0U);
  otelnet_socket_close(&closed);
  start = now_ms();
  ASSERT_EQ(otelnet_socket_connect(&conn, "127.0.0.1", closed_port, 3000U), OTELNET_ERR);
  ASSERT(now_ms() - start < 3500U);
  /* 0 only checks: an address that doesn't answer at once fails at once. */
  start = now_ms();
  ASSERT_EQ(otelnet_socket_connect(&conn, "192.0.2.1", 9U, 0U), OTELNET_ERR);
  ASSERT(now_ms() - start < 500U);
}

static void test_socket_write_after_peer_closed(void) {
  pair_t *p = &s_pairs[0];
  int32_t rc = 1;

  TEST_START("socket_write_after_peer_closed");
  ASSERT(pair_open(p, 80U));
  settle(p, 200U);
  otelnet_socket_close(&p->cconn);
  /* The first sends may still be taken by the system; the peer's reset fails a later one,
   * as an error, not a signal. */
  for (int i = 0; i < 200 && rc >= 0; i++) {
    rc = otelnet_write(&p->srv.t, (const uint8_t *)"x", 1U);
    sleep_ms(10U);
  }
  ASSERT_EQ(rc, OTELNET_ERR);
  pair_close(p);
}

static void test_socket_send_deadline(void) {
  pair_t *p = &s_pairs[0];
  int32_t rc = 0;
  uint64_t took = 0U;
  uint64_t longest_ok = 0U;

  TEST_START("socket_send_deadline");
  ASSERT(pair_open(p, 80U));
  settle(p, 200U);
  (void)memset(s_big, 'x', sizeof(s_big));
  /* The client never reads: the buffers fill, and the send that can't finish gives up once
   * the call has taken the deadline. */
  for (int i = 0; i < 4096 && rc >= 0; i++) {
    uint64_t start = now_ms();

    rc = otelnet_write(&p->srv.t, s_big, sizeof(s_big));
    took = now_ms() - start;
    if (rc >= 0 && took > longest_ok) {
      longest_ok = took;
    }
  }
  ASSERT_EQ(rc, OTELNET_ERR);
  ASSERT(took + 50U >= OTELNET_SOCKET_SEND_DEADLINE_MS);
  ASSERT(took < OTELNET_SOCKET_SEND_DEADLINE_MS + 1500U);
  ASSERT(longest_ok < OTELNET_SOCKET_SEND_DEADLINE_MS + 1500U);
  pair_close(p);
}

static void test_socket_wait_any(void) {
  otelnet_socket_conn_t unused;
  otelnet_socket_conn_t extra;
  otelnet_socket_conn_t waiting;
  otelnet_socket_conn_t *const conns[] = {&s_listener, &s_pairs[0].sconn, &s_pairs[1].sconn,
                                          &s_pairs[2].sconn, &unused};
  uint64_t end;
  uint64_t slowest = 0U;
  int32_t found = 0;

  TEST_START("socket_wait_any");
  otelnet_socket_init(&unused);
  for (size_t i = 0U; i < PAIRS; i++) {
    ASSERT(pair_open(&s_pairs[i], 80U));
    settle(&s_pairs[i], 200U);
  }
  ASSERT_EQ(otelnet_socket_wait_any(conns, 5U, 100U), 0);
  /* Input on one connection: only it is ready. */
  ASSERT_EQ(otelnet_write(&s_pairs[1].cli.t, (const uint8_t *)"q", 1U), 1);
  ASSERT_EQ(otelnet_socket_wait_any(conns, 5U, 2000U), 1);
  ASSERT(!s_listener.ready && !s_pairs[0].sconn.ready && s_pairs[1].sconn.ready &&
         !s_pairs[2].sconn.ready && !unused.ready);
  /* Decoded but not taken on one, new input on another: both, at once. Each wait returns at
   * once (input is decoded); they are asked again until the new input has arrived. */
  ASSERT_EQ(otelnet_available(&s_pairs[1].srv.t), 1);
  ASSERT_EQ(otelnet_write(&s_pairs[2].cli.t, (const uint8_t *)"z", 1U), 1);
  end = now_ms() + 2000U;
  while (found != 2 && now_ms() < end) {
    uint64_t start = now_ms();
    uint64_t took;

    found = otelnet_socket_wait_any(conns, 5U, 5000U);
    took = now_ms() - start;
    slowest = (took > slowest) ? took : slowest;
    if (found != 2) {
      sleep_ms(2U);
    }
  }
  ASSERT_EQ(found, 2);
  ASSERT(slowest < 100U);
  ASSERT(!s_pairs[0].sconn.ready && s_pairs[1].sconn.ready && s_pairs[2].sconn.ready);
  ASSERT_EQ(otelnet_read(&s_pairs[1].srv.t), 'q');
  pump(&s_pairs[2], 1U, 0U, 1000U);
  ASSERT(got_is(s_pairs[2].s_got, s_pairs[2].s_len, "z"));
  /* A client waiting to be accepted: the listener is ready. */
  ASSERT_EQ(otelnet_socket_connect(&waiting, "127.0.0.1", s_port, 2000U), OTELNET_OK);
  ASSERT_EQ(otelnet_socket_wait_any(conns, 5U, 2000U), 1);
  ASSERT(s_listener.ready);
  ASSERT_EQ(otelnet_socket_accept(&s_listener, 1000U, &extra), 1);
  otelnet_socket_close(&extra);
  otelnet_socket_close(&waiting);
  /* Too many sockets for one wait. */
  ASSERT_EQ(otelnet_socket_wait_any(conns, OTELNET_SOCKET_WAIT_MAX + 1U, 0U), OTELNET_ERR);
  for (size_t i = 0U; i < PAIRS; i++) {
    pair_close(&s_pairs[i]);
  }
}

static void test_socket_connections_are_independent(void) {
  static const uint16_t widths[PAIRS] = {81U, 82U, 83U};
  char want[16];

  TEST_START("socket_connections_are_independent");
  for (size_t i = 0U; i < PAIRS; i++) {
    ASSERT(pair_open(&s_pairs[i], widths[i]));
  }
  for (size_t i = 0U; i < PAIRS; i++) {
    settle(&s_pairs[i], 200U);
  }
  /* Each server heard only its own client's window. */
  for (size_t i = 0U; i < PAIRS; i++) {
    (void)snprintf(want, sizeof(want), "W%ux24;", (unsigned)widths[i]);
    ASSERT(strcmp(s_pairs[i].events, want) == 0);
  }
  /* One client goes; the others go on both ways. */
  otelnet_socket_close(&s_pairs[1].cconn);
  ASSERT_EQ(otelnet_write(&s_pairs[0].cli.t, (const uint8_t *)"a0", 2U), 2);
  ASSERT_EQ(otelnet_write(&s_pairs[2].cli.t, (const uint8_t *)"a2", 2U), 2);
  ASSERT_EQ(otelnet_write(&s_pairs[0].srv.t, (const uint8_t *)"b0", 2U), 2);
  ASSERT_EQ(otelnet_write(&s_pairs[2].srv.t, (const uint8_t *)"b2", 2U), 2);
  pump(&s_pairs[1], 1000U, 0U, 1000U);
  pump(&s_pairs[0], 2U, 2U, 2000U);
  pump(&s_pairs[2], 2U, 2U, 2000U);
  ASSERT(s_pairs[1].s_ended);
  ASSERT(got_is(s_pairs[0].s_got, s_pairs[0].s_len, "a0"));
  ASSERT(got_is(s_pairs[0].c_got, s_pairs[0].c_len, "b0"));
  ASSERT(got_is(s_pairs[2].s_got, s_pairs[2].s_len, "a2"));
  ASSERT(got_is(s_pairs[2].c_got, s_pairs[2].c_len, "b2"));
  ASSERT(!s_pairs[0].s_ended && !s_pairs[2].s_ended);
  for (size_t i = 0U; i < PAIRS; i++) {
    pair_close(&s_pairs[i]);
  }
}

static void test_socket_refuse_waiting(void) {
  otelnet_socket_conn_t clients[2];
  pair_t *p = &s_pairs[0];

  TEST_START("socket_refuse_waiting");
  ASSERT_EQ(otelnet_socket_refuse_waiting(&s_listener), 0);
  for (size_t i = 0U; i < 2U; i++) {
    ASSERT_EQ(otelnet_socket_connect(&clients[i], "127.0.0.1", s_port, 2000U), OTELNET_OK);
  }
  sleep_ms(100U);
  ASSERT_EQ(otelnet_socket_refuse_waiting(&s_listener), 2);
  /* Each turned-away client sees its connection closed. */
  for (size_t i = 0U; i < 2U; i++) {
    otelnet_io_t io;
    otelnet_mem_t cmem = {p->c_rx, sizeof(p->c_rx), p->c_sb, sizeof(p->c_sb), p->c_slots, 8U};
    uint64_t end = now_ms() + 2000U;
    int32_t a = 0;

    otelnet_socket_attach(&clients[i], &p->cli.t, &io);
    ASSERT_EQ(otelnet_client_init(&p->cli, &io, &cmem), OTELNET_OK);
    while (a >= 0 && now_ms() < end) {
      (void)otelnet_socket_wait(&clients[i], 50U);
      a = otelnet_available(&p->cli.t);
    }
    ASSERT_EQ(a, OTELNET_ERR);
    otelnet_socket_close(&clients[i]);
  }
}

static void test_socket_urgent_data_stays_in_the_stream(void) {
  pair_t *p = &s_pairs[0];
  otelnet_socket_conn_t *const one[] = {&p->sconn};

  TEST_START("socket_urgent_data_stays_in_the_stream");
  ASSERT(pair_open(p, 80U));
  settle(p, 200U);
  (void)memset(p->events, 0, sizeof(p->events));
  /* A Synch (RFC 854): IAC in the stream, DM as urgent data, then data. Taken out of the
   * stream, the DM would leave IAC 'a': a warning, and the 'a' lost. */
  ASSERT(raw_send(&p->cconn, OTELNET_CMD_IAC, 0));
  ASSERT(raw_send(&p->cconn, OTELNET_CMD_DM, MSG_OOB));
  ASSERT(raw_send(&p->cconn, (uint8_t)'a', 0));
  pump(p, 1U, 0U, 2000U);
  ASSERT(got_is(p->s_got, p->s_len, "a"));
  ASSERT(strcmp(p->events, "") == 0);
  /* All of it read: the waits time out. */
  ASSERT_EQ(otelnet_socket_wait(&p->sconn, 100U), 0);
  ASSERT_EQ(otelnet_socket_wait_any(one, 1U, 100U), 0);
  /* Urgent data left unread out of the stream (SO_OOBINLINE off) wakes no wait either:
   * Winsock reports it among the exceptions, where only a connect looks. */
  ASSERT(set_oob_inline(&p->sconn, false));
  ASSERT(raw_send(&p->cconn, OTELNET_CMD_DM, MSG_OOB));
  sleep_ms(50U);
  ASSERT_EQ(otelnet_socket_wait(&p->sconn, 100U), 0);
  ASSERT_EQ(otelnet_socket_wait_any(one, 1U, 100U), 0);
  pair_close(p);
}

static void test_socket_is_not_inherited(void) {
  pair_t *p = &s_pairs[0];

  TEST_START("socket_is_not_inherited");
  ASSERT(pair_open(p, 80U));
  /* A program the process starts gets none of them: the listening socket, an accepted
   * one, a connected one. */
  ASSERT(!inherited(&s_listener));
  ASSERT(!inherited(&p->sconn));
  ASSERT(!inherited(&p->cconn));
  pair_close(p);
}

int main(void) {
  int8_t listening = otelnet_socket_listen(&s_listener, 0U, 4);

  s_port = otelnet_socket_port(&s_listener);
  if (listening != OTELNET_OK || s_port == 0U) {
    printf("could not listen on loopback\n");
    h_tests_fail++;
  } else {
    printf("\n--- the socket port, over loopback (port %u) ---\n", (unsigned)s_port);
    RUN(test_socket_data_both_ways);
    RUN(test_socket_peer_close_ends_the_input);
    RUN(test_socket_wait_pending_and_timeout);
    RUN(test_socket_connect_timeout);
    RUN(test_socket_write_after_peer_closed);
    RUN(test_socket_send_deadline);
    RUN(test_socket_wait_any);
    RUN(test_socket_connections_are_independent);
    RUN(test_socket_refuse_waiting);
    RUN(test_socket_urgent_data_stays_in_the_stream);
    RUN(test_socket_is_not_inherited);
  }
  otelnet_socket_close(&s_listener);
  printf("\n%d tests, %d failures\n", h_tests_run, h_tests_fail);
  return (h_tests_fail == 0) ? 0 : 1;
}

/*################################### END OF FILE ######################################*/
