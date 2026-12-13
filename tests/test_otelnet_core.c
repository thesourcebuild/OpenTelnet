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

static void test_output_is_gathered(void) {
  static const uint8_t abc[] = {IAC, SB, 200U, 'a', 'b', 'c', IAC, SE};
  static const uint8_t nop[] = {IAC, OTELNET_CMD_NOP};
  uint8_t data[300];
  uint8_t want[300];
  uint8_t out[H_BUF_SIZE];

  TEST_START("output_is_gathered");
  h_open_bare(0U, false);
  /* A message: one send, not one per piece. */
  ASSERT_EQ(otelnet_send_sb(h_t, 200U, &abc[3], 3U), OTELNET_OK);
  ASSERT_EQ(h_fake.sends, 1);
  ASSERT_BYTES(out, h_sent(out), abc);

  /* 100 x 0xFF: 200 bytes to send, a full buffer and the rest. */
  memset(data, 0xFF, 100U);
  memset(want, 0xFF, 200U);
  h_fake.sends = 0;
  ASSERT_EQ(otelnet_write(h_t, data, 100U), 100);
  ASSERT_EQ(h_fake.sends, 2);
  h_assert_bytes(out, h_sent(out), want, 200U, __LINE__);

  /* A long stretch with nothing to escape: one send, straight from the caller's buffer. */
  memset(data, 'x', sizeof(data));
  h_fake.sends = 0;
  ASSERT_EQ(otelnet_write(h_t, data, 300U), 300);
  ASSERT_EQ(h_fake.sends, 1);
  h_assert_bytes(out, h_sent(out), data, 300U, __LINE__);

  /* What is gathered goes first, then the long stretch. */
  data[0] = 'a';
  data[1] = 0xFFU;
  want[0] = 'a';
  want[1] = 0xFFU;
  want[2] = 0xFFU;
  memset(&want[3], 'x', 200U);
  h_fake.sends = 0;
  ASSERT_EQ(otelnet_write(h_t, data, 202U), 202);
  ASSERT_EQ(h_fake.sends, 2);
  h_assert_bytes(out, h_sent(out), want, 203U, __LINE__);

  /* A message longer than the buffer: a full buffer and the rest. */
  memset(data, 'x', sizeof(data));
  want[0] = IAC;
  want[1] = SB;
  want[2] = 200U;
  memset(&want[3], 'x', 200U);
  want[203] = IAC;
  want[204] = SE;
  h_fake.sends = 0;
  ASSERT_EQ(otelnet_send_sb(h_t, 200U, data, 200U), OTELNET_OK);
  ASSERT_EQ(h_fake.sends, 2);
  h_assert_bytes(out, h_sent(out), want, 205U, __LINE__);

  /* A send that fails leaves nothing gathered for the next message. */
  h_fake.sends = 0;
  h_fake.fail_send_at = 2;
  ASSERT_EQ(otelnet_send_sb(h_t, 200U, data, 200U), OTELNET_ERR);
  h_fake.fail_send_at = 0;
  h_fake.sends = 0;
  (void)h_sent(out);
  ASSERT_EQ(otelnet_send_command(h_t, OTELNET_CMD_NOP), OTELNET_OK);
  ASSERT_EQ(h_fake.sends, 1);
  ASSERT_BYTES(out, h_sent(out), nop);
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

static void test_read_into_text_input(void) {
  static const uint8_t raw[] = {'a', OTELNET_NVT_CR, IAC, DO, OTELNET_OPT_TM, OTELNET_NVT_LF,
                                'b'};
  static const uint8_t first[] = {'a', OTELNET_NVT_LF};
  static const uint8_t will_tm[] = {IAC, WILL, OTELNET_OPT_TM};
  uint8_t buf[16];
  uint8_t out[H_BUF_SIZE];

  TEST_START("read_into_text_input");
  h_open_server(0U, false, true);
  otelnet_set_text_input(h_t, true);
  h_peer_send(raw, sizeof(raw));
  ASSERT_EQ(otelnet_read_into(h_t, buf, sizeof(buf)), 2); /* "a" and the CR as LF, stops at DO TM */
  ASSERT_BYTES(buf, 2, first);
  ASSERT_EQ(h_sent(out), 0);
  ASSERT_EQ(otelnet_read_into(h_t, buf, sizeof(buf)), 1); /* answers, drops the LF, then "b" */
  ASSERT_BYTES(out, h_sent(out), will_tm);
  ASSERT_EQ(buf[0], 'b');
  ASSERT(!otelnet_pending(h_t));
}

/*=======================================================================================
 * Registration and init
 *=======================================================================================*/

static void test_use_refusals(void) {
  static const otelnet_option_t big = {201U, 100U, NULL, NULL, 0U};
  static const otelnet_option_t own = {202U, 1U, NULL, NULL, 0U};
  static const otelnet_option_t own2 = {203U, 1U, NULL, NULL, 0U};
  otelnet_io_t io;

  TEST_START("use_refusals");
  h_open_server(0U, false, true); /* 5 of 8 entries used */
  ASSERT_EQ(otelnet_use(h_t, &otelnet_opt_binary, NULL, OTELNET_POLICY_LOCAL), OTELNET_OK);
  ASSERT_EQ(otelnet_use(h_t, &otelnet_opt_binary, NULL, OTELNET_POLICY_LOCAL), OTELNET_ERR);
  ASSERT_EQ(otelnet_use(h_t, &big, NULL, OTELNET_POLICY_LOCAL), OTELNET_ERR); /* min_sb */
  ASSERT_EQ(otelnet_use(h_t, &own, NULL, OTELNET_POLICY_ONE_SHOT), OTELNET_ERR);
  ASSERT_EQ(otelnet_use(h_t, &own, NULL, OTELNET_POLICY_LOCAL), OTELNET_OK);
  /* Our side of TTYPE needs its names; LINEMODE needs a state for either side. */
  ASSERT_EQ(otelnet_use(h_t, &otelnet_opt_ttype, NULL, OTELNET_POLICY_LOCAL), OTELNET_ERR);
  ASSERT_EQ(otelnet_use(h_t, &otelnet_opt_linemode, NULL, OTELNET_POLICY_REMOTE), OTELNET_ERR);
  ASSERT_EQ(otelnet_use(h_t, &otelnet_opt_eor, NULL, OTELNET_POLICY_LOCAL), OTELNET_OK);
  ASSERT_EQ(otelnet_use(h_t, &own2, NULL, OTELNET_POLICY_LOCAL), OTELNET_ERR); /* full */
  h_open_bare(0U, false);
  ASSERT_EQ(otelnet_use(h_t, &otelnet_opt_ttype, NULL, OTELNET_POLICY_REMOTE), OTELNET_OK);
  h_reset(0U);
  io = h_io(false);
  h_mem.slot_count = 4U;
  ASSERT_EQ(otelnet_server_init(&h_srv, &io, &h_mem), OTELNET_ERR); /* needs 5 */
  h_mem.slot_count = 3U;
  ASSERT_EQ(otelnet_client_init(&h_cli, &io, &h_mem), OTELNET_ERR); /* needs 4 */
  h_mem.slot_count = H_SLOTS;
  h_mem.sb_size = 4U;
  ASSERT_EQ(otelnet_server_init(&h_srv, &io, &h_mem), OTELNET_ERR); /* NAWS needs 5 */
  h_mem.sb_size = 1U;
  ASSERT_EQ(otelnet_client_init(&h_cli, &io, &h_mem), OTELNET_ERR); /* STATUS needs 2 */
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
#define RANDOM_DIGEST 0xE276AF71U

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
    otelnet_set_text_input(h_t, (round % 4) == 1);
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
 * Every option at once: cut payloads and random input
 *=======================================================================================*/

#define ALL_SB 128U /* LINEMODE needs 92 */

/** The options that carry state, with the same settings each time. */
static otelnet_naws_t s_naws;
static otelnet_ttype_t s_ttype;
static otelnet_tspeed_t s_tspeed;
static otelnet_xdisploc_t s_xdisploc;
static otelnet_environ_t s_env_new;
static otelnet_environ_t s_env_old;
static otelnet_charset_t s_charset;
static otelnet_lflow_t s_lflow;
static otelnet_linemode_t s_linemode;
static otelnet_comport_t s_comport;

/** Every option OpenTelnet has, both sides (TIMING-MARK one-shot), on a fresh connection:
 *  a server (its own five keep their policies) or a bare one. */
static void open_all_options(size_t chunk, bool flush, bool server) {
  static const char *const names[] = {"XTERM", "VT100"};
  static const char *const sets[] = {"UTF-8", "ISO-8859-1"};
  static const otelnet_env_var_t vars[] = {
      {OTELNET_ENV_VAR, {(const uint8_t *)"USER", 4U}, {(const uint8_t *)"joe", 3U}, false},
      {OTELNET_ENV_USERVAR, {(const uint8_t *)"X\001", 2U}, {(const uint8_t *)"\377", 1U}, false},
  };
  static const otelnet_slc_t slc[OTELNET_SLC_COUNT] = {
      {0U, 0U}, {0U, 0U}, {OTELNET_SLC_VALUE | OTELNET_SLC_FLUSHOUT, 3U}, {0U, 0U}, {0U, 0U},
      {0U, 0U}, {0U, 0U}, {OTELNET_SLC_CANTCHANGE, 4U}, {0U, 0U}, {OTELNET_SLC_VALUE, 127U},
  };
  const otelnet_option_t *const options[] = {
      &otelnet_opt_binary,   &otelnet_opt_echo,    &otelnet_opt_sga,      &otelnet_opt_status,
      &otelnet_opt_tm,       &otelnet_opt_ttype,   &otelnet_opt_eor,      &otelnet_opt_naws,
      &otelnet_opt_tspeed,   &otelnet_opt_lflow,   &otelnet_opt_linemode, &otelnet_opt_xdisploc,
      &otelnet_opt_environ,  &otelnet_opt_new_environ, &otelnet_opt_charset, &otelnet_opt_comport,
  };
  void *const states[] = {NULL,        NULL,     NULL,        NULL,        NULL,       &s_ttype,
                          NULL,        &s_naws,  &s_tspeed,   &s_lflow,    &s_linemode, &s_xdisploc,
                          &s_env_old,  &s_env_new, &s_charset, &s_comport};

  h_sb_size = ALL_SB;
  h_slot_count = H_SLOTS_MAX;
  if (server) {
    h_open_server(chunk, flush, false);
  } else {
    h_open_bare(chunk, flush);
  }
  h_sb_size = H_SB_SIZE;
  h_slot_count = H_SLOTS;
  memset(&s_naws, 0, sizeof(s_naws));
  memset(&s_ttype, 0, sizeof(s_ttype));
  s_ttype.names = names;
  s_ttype.count = 2U;
  s_tspeed.tx = 38400U;
  s_tspeed.rx = 9600U;
  s_xdisploc.display = "h:0";
  memset(&s_env_new, 0, sizeof(s_env_new));
  s_env_new.vars = vars;
  s_env_new.count = 2U;
  s_env_old = s_env_new;
  memset(&s_charset, 0, sizeof(s_charset));
  s_charset.names = sets;
  s_charset.count = 2U;
  s_lflow.restart = OTELNET_LFLOW_RESTART_XON;
  memset(&s_linemode, 0, sizeof(s_linemode));
  s_linemode.mode = OTELNET_LM_MODE_EDIT;
  s_linemode.slc = slc;
  memset(&s_comport, 0, sizeof(s_comport));
  for (size_t i = 0; i < sizeof(options) / sizeof(options[0]); i++) {
    uint8_t policy = (options[i] == &otelnet_opt_tm)
                         ? OTELNET_POLICY_ONE_SHOT
                         : (uint8_t)(OTELNET_POLICY_LOCAL | OTELNET_POLICY_REMOTE);

    /* The server's own five are already registered: that use is refused. */
    (void)otelnet_use(h_t, options[i], states[i], policy);
  }
}

/** One whole message of each option, payload after the option byte. */
typedef struct {
  uint8_t option;
  uint8_t len;
  uint8_t payload[24];
} cut_case_t;

static const cut_case_t k_cuts[] = {
    {OTELNET_OPT_TTYPE, 3U, {0, 'X', 'T'}},
    {OTELNET_OPT_TTYPE, 1U, {1}},
    {OTELNET_OPT_TSPEED, 11U, {0, '3', '8', '4', '0', '0', ',', '9', '6', '0', '0'}},
    {OTELNET_OPT_XDISPLOC, 4U, {0, 'h', ':', '0'}},
    {OTELNET_OPT_LFLOW, 1U, {2}},
    {OTELNET_OPT_NEW_ENVIRON, 10U, {0, 0, 'U', 2, 1, 1, 'j', 3, 'S', 1}},
    {OTELNET_OPT_NEW_ENVIRON, 4U, {1, 0, 'U', 3}},
    {OTELNET_OPT_ENVIRON, 9U, {0, 3, 'A', 0, 1, 'B', 1, 'C', 0}},
    {OTELNET_OPT_ENVIRON, 3U, {1, 1, 'U'}},
    {OTELNET_OPT_CHARSET, 17U, {1, '[', 'T', 'T', 'A', 'B', 'L', 'E', ' ', ']', 1, ';', 'U', 'T', 'F', '-', '8'}},
    {OTELNET_OPT_CHARSET, 6U, {2, 'U', 'T', 'F', '-', '8'}},
    {OTELNET_OPT_CHARSET, 2U, {4, 1}},
    {OTELNET_OPT_LINEMODE, 2U, {1, 3}},
    {OTELNET_OPT_LINEMODE, 13U, {3, 3, 2, 3, 0, 3, 0, 31, 2, 5, 10, 0x82, 8}},
    {OTELNET_OPT_LINEMODE, 5U, {OTELNET_CMD_DO, 2, 0xFF, 0, 1}},
    {OTELNET_OPT_LINEMODE, 2U, {OTELNET_CMD_WILL, 2}},
    {OTELNET_OPT_COM_PORT, 5U, {1, 0, 0, 0x25, 0x80}},
    {OTELNET_OPT_COM_PORT, 2U, {0, 'a'}},
    {OTELNET_OPT_COM_PORT, 5U, {101, 0, 0, 0, 1}},
    {OTELNET_OPT_COM_PORT, 2U, {5, 7}},
    {OTELNET_OPT_COM_PORT, 1U, {109}},
    {OTELNET_OPT_STATUS, 12U, {0, OTELNET_CMD_WILL, 1, OTELNET_CMD_DO, 240, 240, OTELNET_CMD_SB, 31, 0, 240, 240, 240}},
    {OTELNET_OPT_STATUS, 1U, {1}},
    {OTELNET_OPT_NAWS, 4U, {0, 80, 0, 24}},
};

/** IAC SB opt payload IAC SE, 0xFF doubled; the length written. */
static size_t put_sb(uint8_t *out, uint8_t option, const uint8_t *payload, size_t len) {
  size_t n = 0U;

  out[n++] = IAC;
  out[n++] = SB;
  out[n++] = option;
  for (size_t i = 0; i < len; i++) {
    out[n++] = payload[i];
    if (payload[i] == IAC) {
      out[n++] = IAC;
    }
  }
  out[n++] = IAC;
  out[n++] = SE;
  return n;
}

/** Every option on, both sides: the peer's DO and WILL for each, answered. */
static void all_options_on(void) {
  static const uint8_t codes[] = {0, 1, 3, 5, 24, 25, 31, 32, 33, 34, 35, 36, 39, 42, 44};
  uint8_t raw[6U * sizeof(codes)];
  uint8_t data[H_BUF_SIZE];
  size_t n = 0U;

  for (size_t i = 0; i < sizeof(codes); i++) {
    raw[n++] = IAC;
    raw[n++] = OTELNET_CMD_DO;
    raw[n++] = codes[i];
    raw[n++] = IAC;
    raw[n++] = OTELNET_CMD_WILL;
    raw[n++] = codes[i];
  }
  ASSERT(h_decode(raw, n, data) >= 0);
}

static void test_every_cut_payload(void) {
  uint8_t raw[64];
  uint8_t data[H_BUF_SIZE];
  size_t messages = 0U;

  TEST_START("every_cut_payload");
  open_all_options(0U, false, false);
  all_options_on();
  for (size_t c = 0; c < sizeof(k_cuts) / sizeof(k_cuts[0]); c++) {
    for (size_t cut = 0; cut <= k_cuts[c].len; cut++) {
      size_t n = put_sb(raw, k_cuts[c].option, k_cuts[c].payload, cut);

      ASSERT(h_decode(raw, n, data) == 0);
      ASSERT(!h_t->ended && !otelnet_pending(h_t));
      messages++;
    }
  }
  h_fake.out_len = 0U;
  h_events[0] = '\0';
  ASSERT(messages > 100U);
}

/** Random input that often names an option or a sub-command. */
static uint8_t random_option_byte(void) {
  static const uint8_t codes[] = {0, 1, 3, 5, 6, 24, 25, 31, 32, 33, 34, 35, 36, 39, 42, 44};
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
  case 3U:
    byte = codes[next_rand() % sizeof(codes)];
    break;
  case 4U:
    byte = (uint8_t)(next_rand() % 8U); /* IS, SEND, VAR, VALUE, ESC, MODE, SLC ... */
    break;
  default:
    byte = (uint8_t)next_rand();
    break;
  }
  return byte;
}

/** The digest of test_random_all_options: the Python twin must give the same. */
#define RANDOM_ALL_DIGEST 0xD8348FC4U

static void test_random_all_options(void) {
  uint8_t raw[800];

  TEST_START("random_all_options");
  s_digest = 2166136261U;
  s_rand = 88675123U;
  for (int round = 0; round < 300; round++) {
    size_t len = next_rand() % sizeof(raw);
    size_t chunk = 1U + (next_rand() % (H_RX_SIZE + 20U));
    int32_t rc;

    open_all_options(chunk, (round % 2) == 0, (round % 3) == 0);
    for (size_t i = 0; i < len; i++) {
      raw[i] = random_option_byte();
    }
    h_peer_send(raw, len);
    rc = otelnet_available(h_t);
    while (rc > 0 || (rc == 0 && h_fake.in_pos < h_fake.in_len)) {
      ASSERT(h_t->sb_len <= ALL_SB && !h_t->in_handler);
      if (rc > 0) {
        int32_t b = otelnet_read(h_t);
        uint8_t byte = (uint8_t)b;

        ASSERT(b >= 0);
        digest_bytes(&byte, 1U);
      }
      digest_bytes(h_fake.out, h_fake.out_len);
      digest_bytes((const uint8_t *)h_events, strlen(h_events));
      h_fake.out_len = 0U;
      h_events[0] = '\0';
      rc = otelnet_available(h_t);
    }
    ASSERT(rc >= 0);
    ASSERT(!otelnet_pending(h_t));
  }
  ASSERT_EQ(s_digest, RANDOM_ALL_DIGEST);
}

/*=======================================================================================
 * Options' state
 *=======================================================================================*/

static void test_environ_swap_is_the_old_options_alone(void) {
  static const otelnet_env_var_t vars[] = {
      {OTELNET_ENV_VAR, {(const uint8_t *)"USER", 4U}, {(const uint8_t *)"joe", 3U}, false},
  };
  static const uint8_t do_both[] = {IAC, DO, OTELNET_OPT_NEW_ENVIRON, IAC, DO, OTELNET_OPT_ENVIRON};
  static const uint8_t will_both[] = {IAC, WILL, OTELNET_OPT_NEW_ENVIRON,
                                      IAC, WILL, OTELNET_OPT_ENVIRON};
  /* A server that swaps VAR and VALUE (RFC 1571) asks with the old ENVIRON... */
  static const uint8_t old_send[] = {IAC, SB, OTELNET_OPT_ENVIRON, 1, 1, 'U', 'S', 'E', 'R',
                                     IAC, SE};
  static const uint8_t old_is[] = {IAC, SB, OTELNET_OPT_ENVIRON, 0, 1, 'U', 'S', 'E', 'R',
                                   0,   'j', 'o', 'e', IAC, SE};
  /* ...and NEW-ENVIRON, whose codes never swap, is still answered with RFC 1572's. */
  static const uint8_t new_send[] = {IAC, SB, OTELNET_OPT_NEW_ENVIRON, 1, IAC, SE};
  static const uint8_t new_is[] = {IAC, SB, OTELNET_OPT_NEW_ENVIRON, 0, 0, 'U', 'S', 'E', 'R',
                                   1,   'j', 'o', 'e', IAC, SE};
  otelnet_environ_t env;
  uint8_t out[H_BUF_SIZE];

  TEST_START("environ_swap_is_the_old_options_alone");
  h_open_bare(0U, false);
  memset(&env, 0, sizeof(env));
  env.vars = vars;
  env.count = 1U;
  /* One state for both, though each should have its own. */
  ASSERT_EQ(otelnet_use(h_t, &otelnet_opt_new_environ, &env, OTELNET_POLICY_LOCAL), OTELNET_OK);
  ASSERT_EQ(otelnet_use(h_t, &otelnet_opt_environ, &env, OTELNET_POLICY_LOCAL), OTELNET_OK);
  (void)h_decode(do_both, sizeof(do_both), out);
  ASSERT_BYTES(out, h_sent(out), will_both);
  (void)h_decode(old_send, sizeof(old_send), out);
  ASSERT_BYTES(out, h_sent(out), old_is);
  (void)h_decode(new_send, sizeof(new_send), out);
  ASSERT_BYTES(out, h_sent(out), new_is);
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
  RUN(test_output_is_gathered);
  RUN(test_decoder_send_failure_ends);
  RUN(test_request_failure_keeps_state);
  RUN(test_recv_once_per_call);
  RUN(test_pending_never_true_without_progress);

  printf("\n--- the handler's rules, read_into ---\n");
  RUN(test_handler_guard);
  RUN(test_end_inside_the_handler);
  RUN(test_handler_changes_take_effect_next);
  RUN(test_read_into_stops_before_control);
  RUN(test_read_into_text_input);

  printf("\n--- registration, init ---\n");
  RUN(test_use_refusals);
  RUN(test_init_starts_clean);

  printf("\n--- names, random input ---\n");
  RUN(test_names);
  RUN(test_random_streams);

  printf("\n--- every option at once ---\n");
  RUN(test_every_cut_payload);
  RUN(test_random_all_options);

  printf("\n--- options' state ---\n");
  RUN(test_environ_swap_is_the_old_options_alone);

  printf("\n%d tests, %d failures\n", h_tests_run, h_tests_fail);
  return (h_tests_fail == 0) ? 0 : 1;
}
