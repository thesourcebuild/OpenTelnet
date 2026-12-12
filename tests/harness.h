/**
 * @file harness.h
 * @brief The test harness shared by OpenTelnet's C tests: a fake connection, the handler
 *        that records events as text, and the read loop OpenLibCLI's engine uses.
 *
 * The fake gives the decoder the peer's bytes in pieces of at most @c chunk (down to one
 * byte per read), records what OpenTelnet sends and how often it flushes, and can fail a
 * send or report the connection gone. Events are recorded as text ("WINDOW 100 40;
 * COMMAND EC"); tests/harness.py writes the same text.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef OTELNET_TEST_HARNESS_H
#define OTELNET_TEST_HARNESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "otelnet.h"

#define H_BUF_SIZE 4096
#define H_RX_SIZE  256U
#define H_SB_SIZE  64U  /* the subnegotiation buffer, unless h_sb_size says otherwise */
#define H_SB_MAX   256U
#define H_SLOTS    8U   /* option table entries, unless h_slot_count says otherwise */
#define H_SLOTS_MAX 16U

/* Assertions --------------------------------------------------------------------------*/

extern int h_tests_run;
extern int h_tests_fail;
extern const char *h_cur_test;

#define TEST_START(name) (h_cur_test = (name), h_tests_run++)

#define ASSERT(cond)                                                                           \
  do {                                                                                         \
    if (!(cond)) {                                                                             \
      fprintf(stderr, "  FAIL [%s] line %d: %s\n", h_cur_test, (int)__LINE__, #cond);          \
      h_tests_fail++;                                                                          \
    }                                                                                          \
  } while (0)

#define ASSERT_EQ(a, b)                                                                        \
  do {                                                                                         \
    long long got_ = (long long)(a);                                                           \
    long long want_ = (long long)(b);                                                          \
    if (got_ != want_) {                                                                       \
      fprintf(stderr, "  FAIL [%s] line %d: %s: expected %lld, got %lld\n", h_cur_test,       \
              (int)__LINE__, #a, want_, got_);                                                 \
      h_tests_fail++;                                                                          \
    }                                                                                          \
  } while (0)

#define ASSERT_BYTES(got, len, want)                                                           \
  h_assert_bytes((got), (len), (want), sizeof(want), __LINE__)
#define ASSERT_EVENTS(want) h_assert_events((want), __LINE__)

#define RUN(test)                                                                              \
  do {                                                                                         \
    int before_ = h_tests_fail;                                                                \
    test();                                                                                    \
    printf("  %s: %s\n", (h_tests_fail == before_) ? "PASS" : "FAIL", #test);                  \
  } while (0)

void h_assert_bytes(const uint8_t *got, int len, const uint8_t *want, size_t want_len, int line);
void h_assert_events(const char *want, int line);

/* The fake connection -----------------------------------------------------------------*/

typedef struct {
  uint8_t in[H_BUF_SIZE];  /* what the peer has sent, not yet taken */
  size_t in_len;
  size_t in_pos;
  size_t chunk;            /* most bytes one recv() returns */
  bool gone;               /* recv() reports the connection gone once the input is taken */
  int fail_send_at;        /* the send (1, 2, ...) that fails, and every later one; 0: none */
  int sends;
  int recvs;
  uint8_t out[H_BUF_SIZE]; /* what OpenTelnet has sent */
  size_t out_len;
  int flushes;
} h_fake_t;

/** What the recording handler does besides recording. */
typedef enum { H_RECORD, H_READ, H_END, H_SET_HANDLER, H_USE } h_mode_t;

extern h_fake_t h_fake;
extern otelnet_server_t h_srv;
extern otelnet_client_t h_cli;
extern otelnet_t *h_t;
extern otelnet_mem_t h_mem;
extern char h_events[H_BUF_SIZE];
extern h_mode_t h_mode;
extern int32_t h_inner_rc[3];
extern int h_handler_calls;
extern size_t h_sb_size;    /* the next h_reset()'s subnegotiation buffer (H_SB_SIZE) */
extern size_t h_slot_count; /* the next h_reset()'s option table entries (H_SLOTS) */

/** Fresh fake and memory; reads return at most @p chunk bytes (0: no limit). */
void h_reset(size_t chunk);
otelnet_io_t h_io(bool flush);

/** A server connection; with @p negotiate the offer is sent, checked and cleared. */
void h_open_server(size_t chunk, bool flush, bool negotiate);

/** A bare connection (no role) on a fresh fake. */
void h_open_bare(size_t chunk, bool flush);

/** A client connection on a fresh fake (its offer is the test's to send). */
void h_open_client(size_t chunk, bool flush);

/** The recording handler, and one that counts its calls apart (+1000). */
void h_handler(otelnet_t *t, const otelnet_event_t *ev, void *ctx);
void h_quiet_handler(otelnet_t *t, const otelnet_event_t *ev, void *ctx);

/** The peer sends @p raw. */
void h_peer_send(const uint8_t *raw, size_t n);

/** Read as OpenLibCLI's engine does until everything sent is taken: the data in @p out,
 *  its length, or -1 on OTELNET_ERR. */
int h_drain(uint8_t *out);
int h_decode(const uint8_t *raw, size_t n, uint8_t *out);

/** What OpenTelnet sent since the last call, in @p out. */
int h_sent(uint8_t *out);

/** Append one event, as text, to h_events. */
void h_describe(const otelnet_event_t *ev);

#endif /* OTELNET_TEST_HARNESS_H */
