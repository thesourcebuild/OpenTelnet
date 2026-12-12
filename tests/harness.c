/**
 * @file harness.c
 * @brief The test harness shared by OpenTelnet's C tests (see harness.h).
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include "harness.h"

int h_tests_run = 0;
int h_tests_fail = 0;
const char *h_cur_test = "?";

h_fake_t h_fake;
otelnet_server_t h_srv;
otelnet_t *h_t;
otelnet_mem_t h_mem;
char h_events[H_BUF_SIZE];
h_mode_t h_mode;
int32_t h_inner_rc[3];
int h_handler_calls;

static uint8_t s_rx[H_RX_SIZE];
static uint8_t s_sb[H_SB_SIZE];
static otelnet_slot_t s_slots[H_SLOTS];
static otelnet_t s_bare;

/** The server's offer: WILL ECHO, WILL SGA, DO NAWS. */
static const uint8_t k_offer[] = {OTELNET_CMD_IAC, OTELNET_CMD_WILL, OTELNET_OPT_ECHO,
                                  OTELNET_CMD_IAC, OTELNET_CMD_WILL, OTELNET_OPT_SGA,
                                  OTELNET_CMD_IAC, OTELNET_CMD_DO,   OTELNET_OPT_NAWS};

void h_assert_bytes(const uint8_t *got, int len, const uint8_t *want, size_t want_len, int line) {
  if (len < 0 || (size_t)len != want_len || (want_len > 0U && memcmp(got, want, want_len) != 0)) {
    fprintf(stderr, "  FAIL [%s] line %d: expected %u bytes:", h_cur_test, line,
            (unsigned)want_len);
    for (size_t i = 0; i < want_len; i++) {
      fprintf(stderr, " %02X", want[i]);
    }
    fprintf(stderr, "; got %d:", len);
    for (int i = 0; i < len; i++) {
      fprintf(stderr, " %02X", got[i]);
    }
    fprintf(stderr, "\n");
    h_tests_fail++;
  }
}

void h_assert_events(const char *want, int line) {
  if (strcmp(h_events, want) != 0) {
    fprintf(stderr, "  FAIL [%s] line %d: events\n    expected: %s\n    got:      %s\n",
            h_cur_test, line, want, h_events);
    h_tests_fail++;
  }
  h_events[0] = '\0';
}

static int32_t fake_recv(void *ctx, uint8_t *buf, size_t max) {
  h_fake_t *f = (h_fake_t *)ctx;
  int32_t result = 0;
  size_t n = f->in_len - f->in_pos;

  f->recvs++;
  if (n > 0U) {
    n = (n > max) ? max : n;
    n = (n > f->chunk) ? f->chunk : n;
    memcpy(buf, &f->in[f->in_pos], n);
    f->in_pos += n;
    result = (int32_t)n;
  } else if (f->gone) {
    result = -1;
  }
  return result;
}

static int32_t fake_send(void *ctx, const uint8_t *buf, size_t len) {
  h_fake_t *f = (h_fake_t *)ctx;
  int32_t result = -1;

  f->sends++;
  if ((f->fail_send_at == 0 || f->sends < f->fail_send_at) && f->out_len + len <= H_BUF_SIZE) {
    memcpy(&f->out[f->out_len], buf, len);
    f->out_len += len;
    result = (int32_t)len;
  }
  return result;
}

static int32_t fake_flush(void *ctx) {
  ((h_fake_t *)ctx)->flushes++;
  return 0;
}

void h_reset(size_t chunk) {
  memset(&h_fake, 0, sizeof(h_fake));
  h_fake.chunk = (chunk == 0U) ? H_BUF_SIZE : chunk;
  h_events[0] = '\0';
  h_mode = H_RECORD;
  h_handler_calls = 0;
  h_mem.rx = s_rx;
  h_mem.rx_size = H_RX_SIZE;
  h_mem.sb = s_sb;
  h_mem.sb_size = H_SB_SIZE;
  h_mem.slots = s_slots;
  h_mem.slot_count = H_SLOTS;
}

otelnet_io_t h_io(bool flush) {
  otelnet_io_t io;

  io.ctx = &h_fake;
  io.recv = fake_recv;
  io.send = fake_send;
  io.flush = flush ? fake_flush : NULL;
  return io;
}

void h_open_server(size_t chunk, bool flush, bool negotiate) {
  otelnet_io_t io;

  h_reset(chunk);
  io = h_io(flush);
  ASSERT_EQ(otelnet_server_init(&h_srv, &io, &h_mem), OTELNET_OK);
  h_t = &h_srv.t;
  otelnet_set_handler(h_t, h_handler, NULL);
  if (negotiate) {
    ASSERT_EQ(otelnet_server_negotiate(&h_srv), OTELNET_OK);
    ASSERT_BYTES(h_fake.out, (int)h_fake.out_len, k_offer);
    h_fake.out_len = 0U;
  }
}

void h_open_bare(size_t chunk, bool flush) {
  otelnet_io_t io;

  h_reset(chunk);
  io = h_io(flush);
  ASSERT_EQ(otelnet_init(&s_bare, &io, &h_mem), OTELNET_OK);
  h_t = &s_bare;
  otelnet_set_handler(h_t, h_handler, NULL);
}

void h_quiet_handler(otelnet_t *t, const otelnet_event_t *ev, void *ctx) {
  (void)t;
  (void)ctx;
  h_handler_calls += 1000;
  h_describe(ev);
}

void h_handler(otelnet_t *t, const otelnet_event_t *ev, void *ctx) {
  uint8_t buf[4];

  (void)ctx;
  h_handler_calls++;
  h_describe(ev);
  switch (h_mode) {
  case H_READ:
    h_inner_rc[0] = otelnet_available(t);
    h_inner_rc[1] = otelnet_read(t);
    h_inner_rc[2] = otelnet_read_into(t, buf, sizeof(buf));
    break;
  case H_END:
    otelnet_end(t);
    break;
  case H_SET_HANDLER:
    otelnet_set_handler(t, h_quiet_handler, NULL);
    break;
  case H_USE:
    h_inner_rc[0] = otelnet_use(t, &otelnet_opt_binary, NULL,
                                (uint8_t)(OTELNET_POLICY_LOCAL | OTELNET_POLICY_REMOTE));
    h_mode = H_RECORD;
    break;
  default:
    break;
  }
}

void h_peer_send(const uint8_t *raw, size_t n) {
  ASSERT(h_fake.in_len + n <= sizeof(h_fake.in));
  if (h_fake.in_len + n <= sizeof(h_fake.in)) {
    memcpy(&h_fake.in[h_fake.in_len], raw, n);
    h_fake.in_len += n;
  }
}

int h_drain(uint8_t *out) {
  int len = 0;
  int32_t rc = otelnet_available(h_t);

  while (rc > 0 || (rc == 0 && otelnet_pending(h_t)) ||
         (rc == 0 && h_fake.in_pos < h_fake.in_len)) {
    if (rc > 0) {
      int32_t b = otelnet_read(h_t);
      ASSERT(b >= 0);
      if (len < H_BUF_SIZE) {
        out[len] = (uint8_t)b;
        len++;
      }
    }
    rc = otelnet_available(h_t);
  }
  return (rc < 0) ? -1 : len;
}

int h_decode(const uint8_t *raw, size_t n, uint8_t *out) {
  h_peer_send(raw, n);
  return h_drain(out);
}

int h_sent(uint8_t *out) {
  int len = (int)h_fake.out_len;

  memcpy(out, h_fake.out, h_fake.out_len);
  h_fake.out_len = 0U;
  return len;
}

static int append_hex(char *line, size_t size, int n, const otelnet_bytes_t *b) {
  for (size_t i = 0; i < b->len && n > 0 && (size_t)n < size - 4U; i++) {
    n += snprintf(&line[n], size - (size_t)n, " %02X", b->ptr[i]);
  }
  return n;
}

void h_describe(const otelnet_event_t *ev) {
  char line[512];
  size_t used = strlen(h_events);
  int n = 0;

  line[0] = '\0';
  switch (ev->type) {
  case OTELNET_EV_WINDOW:
    snprintf(line, sizeof(line), "WINDOW %u %u", ev->window.width, ev->window.height);
    break;
  case OTELNET_EV_COMMAND:
    snprintf(line, sizeof(line), "COMMAND %s", otelnet_command_name(ev->command));
    break;
  case OTELNET_EV_OPTION:
    snprintf(line, sizeof(line), "OPTION %u %s %s%s", ev->option.code,
             ev->option.local ? "local" : "remote", ev->option.on ? "on" : "off",
             ev->option.refused ? " refused" : "");
    break;
  case OTELNET_EV_EOR:
    snprintf(line, sizeof(line), "EOR");
    break;
  case OTELNET_EV_TIMING_MARK:
    snprintf(line, sizeof(line), "TM %s", ev->timing_mark.will ? "will" : "wont");
    break;
  case OTELNET_EV_STATUS:
    n = snprintf(line, sizeof(line), "STATUS %s %u", otelnet_command_name(ev->status.verb),
                 ev->status.option);
    (void)append_hex(line, sizeof(line), n, &ev->status.sb);
    break;
  case OTELNET_EV_SB:
    n = snprintf(line, sizeof(line), "SB %u", ev->sb.option);
    (void)append_hex(line, sizeof(line), n, &ev->sb.data);
    break;
  case OTELNET_EV_WARNING:
    snprintf(line, sizeof(line), "WARN %s %u", otelnet_warning_name(ev->warning.code),
             ev->warning.option);
    break;
  default:
    snprintf(line, sizeof(line), "EVENT %d", (int)ev->type);
    break;
  }
  snprintf(&h_events[used], sizeof(h_events) - used, "%s%s", (used > 0U) ? "; " : "", line);
}
