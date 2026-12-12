/**
 * @file test_otelnet_core.c
 * @brief The procedural tests of the core and the server role: failures injected, the
 *        handler's rules, read_into, the decoding calls' receive rule, registration limits,
 *        the names, and random streams. The byte-level cases are vectors (the JSON files
 *        in tests/vectors, run by test_otelnet_vectors.c). The Python twin's
 *        tests/test_otelnet_core.py has the same cases under the same names.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include "harness.h"

#define IAC OTELNET_CMD_IAC
#define DO  OTELNET_CMD_DO
#define WILL OTELNET_CMD_WILL
#define SB  OTELNET_CMD_SB
#define SE  OTELNET_CMD_SE
#define EC  OTELNET_CMD_EC
#define EL  OTELNET_CMD_EL

/*=======================================================================================
 * Failures and the receive rule
 *=======================================================================================*/

static void test_offer_send_failure_leaves_nothing_pending(void) {
  static const uint8_t asks[] = {IAC, DO, OTELNET_OPT_ECHO};
  static const uint8_t agreed[] = {IAC, WILL, OTELNET_OPT_ECHO};
  uint8_t out[H_BUF_SIZE];

  TEST_START("offer_send_failure_leaves_nothing_pending");
  h_open_server(0U, false, false);
  h_fake.fail_send_at = 1;
  ASSERT_EQ(otelnet_server_negotiate(&h_srv), OTELNET_ERR);
  h_fake.fail_send_at = 0;
  /* Nothing was requested, so the client's DO ECHO is a request of its own: confirmed. */
  (void)h_decode(asks, sizeof(asks), out);
  ASSERT_BYTES(out, h_sent(out), agreed);
}

static void test_give_up_default_and_floor(void) {
  TEST_START("give_up_default_and_floor");
  h_open_server(0U, false, true);
  ASSERT_EQ(h_t->give_up, OTELNET_SB_GIVE_UP_DEFAULT);
  otelnet_set_sb_give_up(h_t, 10U); /* below the buffer: raised to it */
  ASSERT_EQ(h_t->give_up, H_SB_SIZE);
}

static void test_full_buffer_is_decoded(void) {
  uint8_t raw[H_RX_SIZE + 10U];
  uint8_t out[H_BUF_SIZE];

  TEST_START("full_buffer_is_decoded");
  for (size_t i = 0; i < sizeof(raw); i++) {
    raw[i] = (uint8_t)('A' + (i % 26U));
  }
  h_open_server(0U, false, true);
  ASSERT_BYTES(out, h_decode(raw, sizeof(raw), out), raw);
}

static void test_connection_gone_ends_the_input(void) {
  static const uint8_t raw[] = {'a'};

  TEST_START("connection_gone_ends_the_input");
  h_open_server(0U, false, true);
  h_fake.gone = true; /* what the client sent is still read, then the end is reported */
  h_peer_send(raw, sizeof(raw));
  ASSERT_EQ(otelnet_available(h_t), 1);
  ASSERT_EQ(otelnet_read(h_t), 'a');
  ASSERT_EQ(otelnet_available(h_t), OTELNET_ERR);
  ASSERT_EQ(otelnet_available(h_t), OTELNET_ERR);
}

static void test_width_follows_the_input_sent_before_it(void) {
  static const uint8_t will_naws[] = {IAC, WILL, OTELNET_OPT_NAWS};
  static const uint8_t raw[] = {'x', IAC, SB, OTELNET_OPT_NAWS, 0, 90, 0, 40, IAC, SE};
  uint8_t out[H_BUF_SIZE];

  TEST_START("width_follows_the_input_sent_before_it");
  h_open_server(0U, false, true);
  (void)h_decode(will_naws, sizeof(will_naws), out);
  ASSERT_EVENTS("OPTION 31 remote on");
  h_peer_send(raw, sizeof(raw));
  ASSERT_EQ(otelnet_available(h_t), 1);
  ASSERT_EVENTS(""); /* "x" is not read yet: the report waits */
  ASSERT(otelnet_pending(h_t));
  ASSERT_EQ(otelnet_read(h_t), 'x');
  ASSERT(otelnet_pending(h_t));
  ASSERT_EQ(otelnet_available(h_t), 0);
  ASSERT_EVENTS("WINDOW 90 40");
  ASSERT(!otelnet_pending(h_t));
}

static void test_send_failure_is_reported(void) {
  static const uint8_t data[] = {'a', 0xFF, 'b'};

  TEST_START("send_failure_is_reported");
  h_open_server(0U, false, true);
  h_fake.fail_send_at = 1;
  ASSERT_EQ(otelnet_write(h_t, data, sizeof(data)), OTELNET_ERR);
  ASSERT_EQ(otelnet_send_command(h_t, OTELNET_CMD_NOP), OTELNET_ERR);
}

static void test_decoder_send_failure_ends(void) {
  static const uint8_t raw[] = {IAC, DO, OTELNET_OPT_TTYPE, 'a'};
  uint8_t out[H_BUF_SIZE];

  TEST_START("decoder_send_failure_ends");
  h_open_server(0U, false, true);
  h_fake.fail_send_at = 1;
  ASSERT_EQ(h_decode(raw, sizeof(raw), out), -1);
  ASSERT_EQ(otelnet_available(h_t), OTELNET_ERR);
}

static void test_request_failure_keeps_state(void) {
  static const uint8_t will_bin[] = {IAC, WILL, OTELNET_OPT_BINARY};
  static const uint8_t do_bin[] = {IAC, DO, OTELNET_OPT_BINARY};
  uint8_t out[H_BUF_SIZE];

  TEST_START("request_failure_keeps_state");
  h_open_bare(0U, false);
  (void)otelnet_use(h_t, &otelnet_opt_binary, NULL, OTELNET_POLICY_REMOTE);
  h_fake.fail_send_at = 1;
  ASSERT_EQ(otelnet_request_remote(h_t, OTELNET_OPT_BINARY, true), OTELNET_ERR);
  h_fake.fail_send_at = 0;
  (void)h_decode(will_bin, sizeof(will_bin), out); /* the peer's own request: answered */
  ASSERT_BYTES(out, h_sent(out), do_bin);
}

static void test_recv_once_per_call(void) {
  static const uint8_t raw[] = {'a', 'b', 'c'};
  uint8_t out[H_BUF_SIZE];

  TEST_START("recv_once_per_call");
  h_open_server(1U, false, true);
  h_peer_send(raw, sizeof(raw));
  ASSERT_EQ(otelnet_available(h_t), 1);
  ASSERT_EQ(h_fake.recvs, 1);
  (void)otelnet_read(h_t);
  ASSERT_EQ(otelnet_available(h_t), 1); /* the raw byte was used up: one more recv */
  ASSERT_EQ(h_fake.recvs, 2);
  (void)h_drain(out);
  h_fake.recvs = 0;
  ASSERT_EQ(otelnet_available(h_t), 0); /* nothing left: one recv, then 0 */
  ASSERT_EQ(h_fake.recvs, 1);
}

static void test_pending_never_true_without_progress(void) {
  static const uint8_t raw[] = {IAC, SB, OTELNET_OPT_NAWS, 0};
  uint8_t out[H_BUF_SIZE];

  TEST_START("pending_never_true_without_progress");
  h_open_server(0U, false, true);
  ASSERT_EQ(h_decode(raw, sizeof(raw), out), 0); /* a block cut short */
  ASSERT(!otelnet_pending(h_t));
}

/*=======================================================================================
 * The handler's rules and read_into
 *=======================================================================================*/

static void test_handler_guard(void) {
  static const uint8_t raw[] = {IAC, EC, 'a'};
  static const uint8_t data[] = {'a'};
  uint8_t out[H_BUF_SIZE];

  TEST_START("handler_guard");
  h_open_server(0U, false, true);
  h_mode = H_READ;
  ASSERT_BYTES(out, h_decode(raw, sizeof(raw), out), data);
  ASSERT_EQ(h_inner_rc[0], OTELNET_ERR);
  ASSERT_EQ(h_inner_rc[1], OTELNET_ERR);
  ASSERT_EQ(h_inner_rc[2], OTELNET_ERR);
}

static void test_end_inside_the_handler(void) {
  static const uint8_t raw[] = {IAC, EC, IAC, EL, 'a'};
  uint8_t out[H_BUF_SIZE];

  TEST_START("end_inside_the_handler");
  h_open_server(0U, false, true);
  h_mode = H_END;
  ASSERT_EQ(h_decode(raw, sizeof(raw), out), -1);
  ASSERT_EVENTS("COMMAND EC"); /* no further event */
  ASSERT_EQ(otelnet_write(h_t, raw, 1U), OTELNET_ERR);
  ASSERT(!otelnet_pending(h_t));
}

static void test_handler_changes_take_effect_next(void) {
  static const uint8_t raw[] = {IAC, EC, IAC, EL, IAC, DO, OTELNET_OPT_BINARY};
  static const uint8_t will_bin[] = {IAC, WILL, OTELNET_OPT_BINARY};
  uint8_t out[H_BUF_SIZE];

  TEST_START("handler_changes_take_effect_next");
  h_open_server(0U, false, true);
  h_mode = H_SET_HANDLER;
  (void)h_decode(raw, 4U, out);
  ASSERT_EQ(h_handler_calls, 1 + 1000);
  h_open_server(0U, false, true);
  h_mode = H_USE; /* registers BINARY during the first event */
  (void)h_decode(raw, sizeof(raw), out);
  ASSERT_EQ(h_inner_rc[0], OTELNET_OK);
  ASSERT_BYTES(out, h_sent(out), will_bin);
}

static void test_read_into_stops_before_control(void) {
  static const uint8_t raw[] = {'a', 'b', IAC, DO, OTELNET_OPT_TM, 'c', IAC, IAC, 'd'};
  static const uint8_t will_tm[] = {IAC, WILL, OTELNET_OPT_TM};
  static const uint8_t rest[] = {'c', 0xFF, 'd'};
  uint8_t buf[16];
  uint8_t out[H_BUF_SIZE];

  TEST_START("read_into_stops_before_control");
  h_open_server(0U, false, true);
  h_peer_send(raw, sizeof(raw));
  ASSERT_EQ(otelnet_read_into(h_t, buf, sizeof(buf)), 2); /* "ab", stops at DO TM */
  ASSERT_EQ(h_sent(out), 0);                               /* not answered yet */
  ASSERT(otelnet_pending(h_t));
  ASSERT_EQ(otelnet_read_into(h_t, buf, sizeof(buf)), 3); /* answers, then "c", 0xFF, "d" */
  ASSERT_BYTES(out, h_sent(out), will_tm);
  ASSERT_BYTES(buf, 3, rest);
  ASSERT(!otelnet_pending(h_t));
}

/*=======================================================================================
 * Registration and init
 *=======================================================================================*/

static void test_use_refusals(void) {
  static const otelnet_option_t big = {201U, 100U, NULL, NULL};
  static const otelnet_option_t own = {202U, 1U, NULL, NULL};
  static const otelnet_option_t own2 = {203U, 1U, NULL, NULL};
  otelnet_io_t io;

  TEST_START("use_refusals");
  h_open_server(0U, false, true); /* 5 of 8 entries used */
  ASSERT_EQ(otelnet_use(h_t, &otelnet_opt_binary, NULL, OTELNET_POLICY_LOCAL), OTELNET_OK);
  ASSERT_EQ(otelnet_use(h_t, &otelnet_opt_binary, NULL, OTELNET_POLICY_LOCAL), OTELNET_ERR);
  ASSERT_EQ(otelnet_use(h_t, &big, NULL, OTELNET_POLICY_LOCAL), OTELNET_ERR); /* min_sb */
  ASSERT_EQ(otelnet_use(h_t, &own, NULL, OTELNET_POLICY_ONE_SHOT), OTELNET_ERR);
  ASSERT_EQ(otelnet_use(h_t, &own, NULL, OTELNET_POLICY_LOCAL), OTELNET_OK);
  ASSERT_EQ(otelnet_use(h_t, &otelnet_opt_eor, NULL, OTELNET_POLICY_LOCAL), OTELNET_OK);
  ASSERT_EQ(otelnet_use(h_t, &own2, NULL, OTELNET_POLICY_LOCAL), OTELNET_ERR); /* full */
  h_reset(0U);
  io = h_io(false);
  h_mem.slot_count = 4U;
  ASSERT_EQ(otelnet_server_init(&h_srv, &io, &h_mem), OTELNET_ERR); /* needs 5 */
  h_mem.slot_count = H_SLOTS;
  h_mem.sb_size = 4U;
  ASSERT_EQ(otelnet_server_init(&h_srv, &io, &h_mem), OTELNET_ERR); /* NAWS needs 5 */
}

static void test_init_starts_clean(void) {
  static const uint8_t raw[] = {IAC, EC};
  uint8_t out[H_BUF_SIZE];
  otelnet_io_t io;

  TEST_START("init_starts_clean");
  h_open_server(0U, false, true);
  otelnet_end(h_t);
  io = h_io(false);
  ASSERT_EQ(otelnet_init(h_t, &io, &h_mem), OTELNET_OK);
  ASSERT_EQ(h_t->slots_used, 0U);
  ASSERT(h_t->handler == NULL);
  ASSERT(!h_t->ended);
  (void)h_decode(raw, sizeof(raw), out);
  ASSERT_EVENTS(""); /* no handler */
}

/*=======================================================================================
 * Names and random input
 *=======================================================================================*/

static void test_names(void) {
  TEST_START("names");
  ASSERT(strcmp(otelnet_command_name(OTELNET_CMD_IAC), "IAC") == 0);
  ASSERT(strcmp(otelnet_command_name(OTELNET_CMD_EOF), "EOF") == 0);
  ASSERT(strcmp(otelnet_command_name(100U), OTELNET_UNASSIGNED) == 0);
  ASSERT(strcmp(otelnet_option_name(OTELNET_OPT_NAWS), "Negotiate About Window Size") == 0);
  ASSERT(strcmp(otelnet_option_name(49U), "FORWARD_X") == 0);
  ASSERT(strcmp(otelnet_option_name(139U), "TELOPT SSPI LOGON") == 0);
  ASSERT(strcmp(otelnet_option_name(255U), "Extended-Options-List") == 0);
  ASSERT(strcmp(otelnet_option_name(50U), OTELNET_UNASSIGNED) == 0);
  ASSERT(strcmp(otelnet_slc_name(30U), "SLC_EEOL") == 0);
  ASSERT(strcmp(otelnet_slc_name(0U), OTELNET_UNASSIGNED) == 0);
  ASSERT(strcmp(otelnet_auth_type_name(15U), "NTLM") == 0);
  ASSERT(strcmp(otelnet_auth_type_name(8U), OTELNET_UNASSIGNED) == 0);
  ASSERT(strcmp(otelnet_encrypt_type_name(12U), "AES_CCM") == 0);
  ASSERT(strcmp(otelnet_encrypt_type_name(6U), OTELNET_UNASSIGNED) == 0);
  ASSERT(strcmp(otelnet_warning_name(OTELNET_WARN_OUT_OF_TURN), "OUT_OF_TURN") == 0);
  ASSERT(strcmp(otelnet_warning_name(99U), OTELNET_UNASSIGNED) == 0);
}

/** xorshift32: the generator the Python twin uses too, so a seed gives the same stream. */
static uint32_t s_rand;
static uint32_t next_rand(void) {
  s_rand ^= s_rand << 13;
  s_rand ^= s_rand >> 17;
  s_rand ^= s_rand << 5;
  return s_rand;
}

static uint8_t random_byte(void) {
  uint32_t r = next_rand();
  uint8_t byte;

  switch (r % 8U) {
  case 0U:
    byte = IAC;
    break;
  case 1U:
    byte = (uint8_t)(OTELNET_CMD_EOF + (next_rand() % 20U)); /* EOF .. IAC */
    break;
  case 2U:
    byte = (uint8_t)(next_rand() % 48U); /* options, NUL, control characters */
    break;
  default:
    byte = (uint8_t)next_rand();
    break;
  }
  return byte;
}

/** FNV-1a over everything a random run observes; the Python twin computes the same. */
static uint32_t s_digest;
static void digest_bytes(const uint8_t *p, size_t n) {
  for (size_t i = 0; i < n; i++) {
    s_digest = (s_digest ^ p[i]) * 16777619U;
  }
}

/** The digest of test_random_streams: the Python twin must give the same. A change to the
 *  protocol changes it in both; a difference between the two is a twin out of step. */
#define RANDOM_DIGEST 0xB54D7B5BU

static void test_random_streams(void) {
  uint8_t raw[600];
  size_t total_raw = 0U;
  size_t total_data = 0U;
  bool bounds_kept = true;

  TEST_START("random_streams");
  s_digest = 2166136261U;
  s_rand = 2463534242U;
  for (int round = 0; round < 400; round++) {
    size_t len = next_rand() % sizeof(raw);
    size_t chunk = 1U + (next_rand() % (H_RX_SIZE + 20U));
    int32_t rc;

    h_open_server(chunk, (round % 2) == 0, (round % 3) != 0);
    for (size_t i = 0; i < len; i++) {
      raw[i] = random_byte();
    }
    h_peer_send(raw, len);
    rc = otelnet_available(h_t);
    while (rc > 0 || (rc == 0 && h_fake.in_pos < h_fake.in_len)) {
      bounds_kept = bounds_kept && h_t->rx_len <= H_RX_SIZE && h_t->rx_pos <= h_t->rx_len &&
                    h_t->state <= 4U && h_t->sb_len <= H_SB_SIZE && !h_t->in_handler;
      if (rc > 0) {
        int32_t b = otelnet_read(h_t);
        uint8_t byte = (uint8_t)b;

        ASSERT(b >= 0);
        digest_bytes(&byte, 1U);
        total_data++;
      }
      digest_bytes(h_fake.out, h_fake.out_len);
      digest_bytes((const uint8_t *)h_events, strlen(h_events));
      h_fake.out_len = 0U;
      h_events[0] = '\0';
      rc = otelnet_available(h_t);
    }
    ASSERT(rc >= 0);
    ASSERT(!otelnet_pending(h_t));
    total_raw += len;
  }
  ASSERT(bounds_kept);
  ASSERT(total_data <= total_raw);
  ASSERT_EQ(s_digest, RANDOM_DIGEST);
}

/*=======================================================================================
 * Main
 *=======================================================================================*/

int main(void) {
  printf("\n--- failures and the receive rule ---\n");
  RUN(test_offer_send_failure_leaves_nothing_pending);
  RUN(test_give_up_default_and_floor);
  RUN(test_full_buffer_is_decoded);
  RUN(test_connection_gone_ends_the_input);
  RUN(test_width_follows_the_input_sent_before_it);
  RUN(test_send_failure_is_reported);
  RUN(test_decoder_send_failure_ends);
  RUN(test_request_failure_keeps_state);
  RUN(test_recv_once_per_call);
  RUN(test_pending_never_true_without_progress);

  printf("\n--- the handler's rules, read_into ---\n");
  RUN(test_handler_guard);
  RUN(test_end_inside_the_handler);
  RUN(test_handler_changes_take_effect_next);
  RUN(test_read_into_stops_before_control);

  printf("\n--- registration, init ---\n");
  RUN(test_use_refusals);
  RUN(test_init_starts_clean);

  printf("\n--- names, random input ---\n");
  RUN(test_names);
  RUN(test_random_streams);

  printf("\n%d tests, %d failures\n", h_tests_run, h_tests_fail);
  return (h_tests_fail == 0) ? 0 : 1;
}
