/**
 * @file test_otelnet_vectors.c
 * @brief Runs the shared test vectors (the JSON files in tests/vectors, turned into
 *        otelnet_vectors.h by tests/gen_vectors.py). tests/test_otelnet_vectors.py runs the
 *        same JSON.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include "harness.h"
#include "otelnet_vectors.h"

/** The application's own options a case registers, by code (kept for the connection). */
static otelnet_option_t s_own[256];

static const otelnet_option_t *option_for(uint8_t code) {
  const otelnet_option_t *opt;

  switch (code) {
  case OTELNET_OPT_BINARY:
    opt = &otelnet_opt_binary;
    break;
  case OTELNET_OPT_ECHO:
    opt = &otelnet_opt_echo;
    break;
  case OTELNET_OPT_SGA:
    opt = &otelnet_opt_sga;
    break;
  case OTELNET_OPT_STATUS:
    opt = &otelnet_opt_status;
    break;
  case OTELNET_OPT_TM:
    opt = &otelnet_opt_tm;
    break;
  case OTELNET_OPT_EOR:
    opt = &otelnet_opt_eor;
    break;
  case OTELNET_OPT_NAWS:
    opt = &otelnet_opt_naws;
    break;
  default:
    s_own[code].code = code;
    s_own[code].min_sb = 1U;
    s_own[code].on_change = NULL;
    s_own[code].on_sb = NULL;
    opt = &s_own[code];
    break;
  }
  return opt;
}

static otelnet_naws_t s_naws;

static void setup(const v_case_t *c) {
  if (strcmp(c->setup, "bare") == 0) {
    h_open_bare(c->chunk, c->flush);
  } else {
    h_open_server(c->chunk, c->flush, strcmp(c->setup, "server") == 0);
  }
  for (size_t i = 0; i < c->use_count; i++) {
    void *state = (c->uses[i].code == OTELNET_OPT_NAWS) ? (void *)&s_naws : NULL;

    ASSERT_EQ(otelnet_use(h_t, option_for(c->uses[i].code), state, c->uses[i].policy),
              OTELNET_OK);
  }
  if (c->give_up > 0U) {
    otelnet_set_sb_give_up(h_t, c->give_up);
  }
  if (c->set_ayt) {
    otelnet_server_set_ayt_answer(&h_srv, c->ayt, c->ayt_len);
  }
  if (c->map_ec_el) {
    otelnet_server_map_ec_el(&h_srv, c->ec, c->el);
  }
}

static int32_t call(const v_step_t *s) {
  int32_t rc = 0;

  if (strcmp(s->call, "request_local") == 0) {
    rc = otelnet_request_local(h_t, (uint8_t)s->args[0], s->args[1] != 0);
  } else if (strcmp(s->call, "request_remote") == 0) {
    rc = otelnet_request_remote(h_t, (uint8_t)s->args[0], s->args[1] != 0);
  } else if (strcmp(s->call, "send_command") == 0) {
    rc = otelnet_send_command(h_t, (uint8_t)s->args[0]);
  } else if (strcmp(s->call, "send_timing_mark") == 0) {
    rc = otelnet_send_timing_mark(h_t);
  } else if (strcmp(s->call, "send_sb") == 0) {
    rc = otelnet_send_sb(h_t, (uint8_t)s->args[0], s->bytes, s->bytes_len);
  } else if (strcmp(s->call, "write") == 0) {
    rc = otelnet_write(h_t, s->bytes, s->bytes_len);
  } else if (strcmp(s->call, "flush") == 0) {
    rc = otelnet_flush(h_t);
  } else if (strcmp(s->call, "end_record") == 0) {
    rc = otelnet_server_end_record(&h_srv);
  } else if (strcmp(s->call, "status_request") == 0) {
    rc = otelnet_status_request(h_t);
  } else if (strcmp(s->call, "naws_set_window") == 0) {
    rc = otelnet_naws_set_window(h_t, (uint16_t)s->args[0], (uint16_t)s->args[1]);
  } else {
    fprintf(stderr, "  unknown call %s\n", s->call);
    h_tests_fail++;
  }
  return rc;
}

static void run_case(const v_case_t *c) {
  uint8_t data[H_BUF_SIZE];
  uint8_t out[H_BUF_SIZE];

  TEST_START(c->name);
  setup(c);
  for (size_t i = 0; i < c->step_count; i++) {
    const v_step_t *s = &c->steps[i];
    int len = 0;

    if (s->call == NULL) {
      for (size_t r = 0; r < s->repeat; r++) {
        h_peer_send(s->in, s->in_len);
      }
      len = h_drain(data);
    } else {
      ASSERT_EQ(call(s), s->rc);
    }
    if (len >= 0) {
      h_assert_bytes(data, len, s->data, s->data_len, (int)(i + 1U));
    }
    h_assert_bytes(out, h_sent(out), s->out, s->out_len, (int)(i + 1U));
    h_assert_events(s->events, (int)(i + 1U));
    if (s->flushes >= 0) {
      ASSERT_EQ(h_fake.flushes, s->flushes);
    }
  }
}

int main(void) {
  size_t count = sizeof(v_cases) / sizeof(v_cases[0]);

  printf("\n--- vectors ---\n");
  for (size_t i = 0; i < count; i++) {
    int before = h_tests_fail;

    run_case(&v_cases[i]);
    printf("  %s: %s\n", (h_tests_fail == before) ? "PASS" : "FAIL", v_cases[i].name);
  }
  printf("\n%d tests, %d failures\n", h_tests_run, h_tests_fail);
  return (h_tests_fail == 0) ? 0 : 1;
}
