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

/** The options' states, set up for each case. */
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
static otelnet_mssp_t s_mssp;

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
  case OTELNET_OPT_TTYPE:
    opt = &otelnet_opt_ttype;
    break;
  case OTELNET_OPT_EOR:
    opt = &otelnet_opt_eor;
    break;
  case OTELNET_OPT_NAWS:
    opt = &otelnet_opt_naws;
    break;
  case OTELNET_OPT_TSPEED:
    opt = &otelnet_opt_tspeed;
    break;
  case OTELNET_OPT_LFLOW:
    opt = &otelnet_opt_lflow;
    break;
  case OTELNET_OPT_LINEMODE:
    opt = &otelnet_opt_linemode;
    break;
  case OTELNET_OPT_XDISPLOC:
    opt = &otelnet_opt_xdisploc;
    break;
  case OTELNET_OPT_ENVIRON:
    opt = &otelnet_opt_environ;
    break;
  case OTELNET_OPT_NEW_ENVIRON:
    opt = &otelnet_opt_new_environ;
    break;
  case OTELNET_OPT_CHARSET:
    opt = &otelnet_opt_charset;
    break;
  case OTELNET_OPT_COM_PORT:
    opt = &otelnet_opt_comport;
    break;
  case OTELNET_OPT_MSSP:
    opt = &otelnet_opt_mssp;
    break;
  case OTELNET_OPT_GMCP:
    opt = &otelnet_opt_gmcp;
    break;
  case OTELNET_OPT_ZMP:
    opt = &otelnet_opt_zmp;
    break;
  default:
    s_own[code].code = code;
    s_own[code].min_sb = 1U;
    s_own[code].on_change = NULL;
    s_own[code].on_sb = NULL;
    s_own[code].state_needed = 0U;
    opt = &s_own[code];
    break;
  }
  return opt;
}

static void *state_for(const v_case_t *c, uint8_t code) {
  void *state = NULL;

  switch (code) {
  case OTELNET_OPT_NAWS:
    state = &s_naws;
    break;
  case OTELNET_OPT_TTYPE:
    state = &s_ttype;
    break;
  case OTELNET_OPT_TSPEED:
    state = &s_tspeed;
    break;
  case OTELNET_OPT_XDISPLOC:
    state = &s_xdisploc;
    break;
  case OTELNET_OPT_NEW_ENVIRON:
    state = &s_env_new;
    break;
  case OTELNET_OPT_ENVIRON:
    state = &s_env_old;
    break;
  case OTELNET_OPT_CHARSET:
    state = &s_charset;
    break;
  case OTELNET_OPT_LFLOW:
    state = c->lflow ? (void *)&s_lflow : NULL;
    break;
  case OTELNET_OPT_LINEMODE:
    state = &s_linemode;
    break;
  case OTELNET_OPT_COM_PORT:
    state = &s_comport;
    break;
  case OTELNET_OPT_MSSP:
    state = &s_mssp;
    break;
  default:
    break;
  }
  return state;
}

static void setup(const v_case_t *c) {
  h_sb_size = (c->sb_size > 0U) ? c->sb_size : H_SB_SIZE;
  if (strcmp(c->setup, "bare") == 0) {
    h_open_bare(c->chunk, c->flush);
  } else if (strcmp(c->setup, "client") == 0) {
    h_open_client(c->chunk, c->flush);
  } else {
    h_open_server(c->chunk, c->flush, strcmp(c->setup, "server") == 0);
  }
  memset(&s_naws, 0, sizeof(s_naws));
  memset(&s_ttype, 0, sizeof(s_ttype));
  s_ttype.names = c->ttype;
  s_ttype.count = c->ttype_count;
  s_tspeed.tx = c->tspeed[0];
  s_tspeed.rx = c->tspeed[1];
  s_xdisploc.display = c->xdisploc;
  memset(&s_env_new, 0, sizeof(s_env_new));
  s_env_new.vars = c->env;
  s_env_new.count = c->env_count;
  s_env_old = s_env_new;
  memset(&s_charset, 0, sizeof(s_charset));
  s_charset.names = c->charset;
  s_charset.count = c->charset_count;
  s_lflow.restart = c->lflow_restart;
  memset(&s_linemode, 0, sizeof(s_linemode));
  s_linemode.mode = c->lm_mode;
  s_linemode.slc = c->lm_slc;
  memset(&s_comport, 0, sizeof(s_comport));
  s_mssp.vars = c->mssp;
  s_mssp.count = c->mssp_count;
  for (size_t i = 0; i < c->use_count; i++) {
    ASSERT_EQ(otelnet_use(h_t, option_for(c->uses[i].code), state_for(c, c->uses[i].code),
                          c->uses[i].policy),
              OTELNET_OK);
  }
  if (c->give_up > 0U) {
    otelnet_set_sb_give_up(h_t, c->give_up);
  }
  otelnet_set_sb_while_asked(h_t, c->sb_while_asked);
  otelnet_set_text_input(h_t, c->text_input);
  if (c->set_ayt) {
    otelnet_server_set_ayt_answer(&h_srv, c->ayt, c->ayt_len);
  }
  if (c->map_ec_el) {
    otelnet_server_map_ec_el(&h_srv, c->ec, c->el);
  }
}

static int32_t call(const v_step_t *s) {
  int32_t rc = 0;
  const int32_t *a = s->args;
  uint8_t flags = 0U;
  uint8_t value = 0U;

  if (strcmp(s->call, "request_local") == 0) {
    rc = otelnet_request_local(h_t, (uint8_t)a[0], a[1] != 0);
  } else if (strcmp(s->call, "request_remote") == 0) {
    rc = otelnet_request_remote(h_t, (uint8_t)a[0], a[1] != 0);
  } else if (strcmp(s->call, "local_enabled") == 0) {
    rc = otelnet_local_enabled(h_t, (uint8_t)a[0]) ? 1 : 0;
  } else if (strcmp(s->call, "remote_enabled") == 0) {
    rc = otelnet_remote_enabled(h_t, (uint8_t)a[0]) ? 1 : 0;
  } else if (strcmp(s->call, "send_command") == 0) {
    rc = otelnet_send_command(h_t, (uint8_t)a[0]);
  } else if (strcmp(s->call, "send_timing_mark") == 0) {
    rc = otelnet_send_timing_mark(h_t);
  } else if (strcmp(s->call, "send_sb") == 0) {
    rc = otelnet_send_sb(h_t, (uint8_t)a[0], s->bytes, s->bytes_len);
  } else if (strcmp(s->call, "write") == 0) {
    rc = otelnet_write(h_t, s->bytes, s->bytes_len);
  } else if (strcmp(s->call, "gmcp_send") == 0) {
    rc = otelnet_gmcp_send(h_t, s->text, s->bytes, s->bytes_len);
  } else if (strcmp(s->call, "zmp_send") == 0) {
    rc = otelnet_zmp_send(h_t, s->strings, s->string_count);
  } else if (strcmp(s->call, "write_text") == 0) {
    rc = otelnet_write_text(h_t, s->bytes, s->bytes_len);
  } else if (strcmp(s->call, "set_text_input") == 0) {
    otelnet_set_text_input(h_t, a[0] != 0);
  } else if (strcmp(s->call, "flush") == 0) {
    rc = otelnet_flush(h_t);
  } else if (strcmp(s->call, "server_negotiate") == 0) {
    rc = otelnet_server_negotiate(&h_srv);
  } else if (strcmp(s->call, "end_record") == 0) {
    rc = otelnet_server_end_record(&h_srv);
  } else if (strcmp(s->call, "status_request") == 0) {
    rc = otelnet_status_request(h_t);
  } else if (strcmp(s->call, "naws_set_window") == 0) {
    rc = otelnet_naws_set_window(h_t, (uint16_t)a[0], (uint16_t)a[1]);
  } else if (strcmp(s->call, "ttype_request") == 0) {
    rc = otelnet_ttype_request(h_t);
  } else if (strcmp(s->call, "tspeed_request") == 0) {
    rc = otelnet_tspeed_request(h_t);
  } else if (strcmp(s->call, "xdisploc_request") == 0) {
    rc = otelnet_xdisploc_request(h_t);
  } else if (strcmp(s->call, "environ_request") == 0) {
    rc = otelnet_environ_request(h_t, (uint8_t)a[0], s->vars, s->var_count);
  } else if (strcmp(s->call, "environ_info") == 0) {
    rc = otelnet_environ_info(h_t, (uint8_t)a[0], s->vars);
  } else if (strcmp(s->call, "charset_request") == 0) {
    rc = otelnet_charset_request(h_t);
  } else if (strcmp(s->call, "lflow_send") == 0) {
    rc = otelnet_lflow_send(h_t, (uint8_t)a[0]);
  } else if (strcmp(s->call, "lflow_set_restart") == 0) {
    rc = otelnet_lflow_set_restart(h_t, (uint8_t)a[0]);
  } else if (strcmp(s->call, "comport_send") == 0) {
    rc = otelnet_comport_send(h_t, (uint8_t)a[0], (uint32_t)a[1]);
  } else if (strcmp(s->call, "comport_confirm") == 0) {
    rc = otelnet_comport_confirm(h_t, (uint8_t)a[0], (uint32_t)a[1]);
  } else if (strcmp(s->call, "comport_notify") == 0) {
    rc = otelnet_comport_notify(h_t, (uint8_t)a[0], (uint8_t)a[1]);
  } else if (strcmp(s->call, "comport_flow") == 0) {
    rc = otelnet_comport_flow(h_t, a[0] != 0);
  } else if (strcmp(s->call, "comport_signature") == 0) {
    rc = otelnet_comport_signature(h_t, s->bytes, s->bytes_len);
  } else if (strcmp(s->call, "linemode_set_mode") == 0) {
    rc = otelnet_linemode_set_mode(h_t, (uint8_t)a[0]);
  } else if (strcmp(s->call, "linemode_mode") == 0) {
    rc = otelnet_linemode_mode(h_t);
  } else if (strcmp(s->call, "linemode_set_slc") == 0) {
    rc = otelnet_linemode_set_slc(h_t, (uint8_t)a[0], (uint8_t)a[1], (uint8_t)a[2]);
  } else if (strcmp(s->call, "linemode_get_slc") == 0) {
    rc = otelnet_linemode_get_slc(h_t, (uint8_t)a[0], &flags, &value);
    rc = (rc == OTELNET_OK) ? (int32_t)((flags << 8) | value) : rc;
  } else if (strcmp(s->call, "linemode_import") == 0) {
    rc = otelnet_linemode_import(h_t, a[0] != 0);
  } else if (strcmp(s->call, "linemode_forwardmask") == 0) {
    rc = otelnet_linemode_forwardmask(h_t, s->bytes, s->bytes_len);
  } else if (strcmp(s->call, "linemode_forwards") == 0) {
    rc = otelnet_linemode_forwards(h_t, (uint8_t)a[0]) ? 1 : 0;
  } else if (strcmp(s->call, "linemode_trap") == 0) {
    rc = otelnet_linemode_trap(h_t, (uint8_t)a[0], &flags);
    rc = (rc != 0) ? (int32_t)((rc << 8) | flags) : 0;
  } else if (strcmp(s->call, "client_negotiate") == 0) {
    rc = otelnet_client_negotiate(&h_cli);
  } else if (strcmp(s->call, "client_send_line") == 0) {
    rc = otelnet_client_send_line(&h_cli, s->bytes, s->bytes_len);
  } else if (strcmp(s->call, "client_send_key") == 0) {
    rc = otelnet_client_send_key(&h_cli, (uint8_t)a[0]);
  } else if (strcmp(s->call, "client_send_command") == 0) {
    rc = otelnet_client_send_command(&h_cli, (uint8_t)a[0]);
  } else if (strcmp(s->call, "client_set_window") == 0) {
    rc = otelnet_client_set_window(&h_cli, (uint16_t)a[0], (uint16_t)a[1]);
  } else if (strcmp(s->call, "client_local_echo") == 0) {
    rc = otelnet_client_local_echo(&h_cli) ? 1 : 0;
  } else if (strcmp(s->call, "client_line_mode") == 0) {
    rc = otelnet_client_line_mode(&h_cli) ? 1 : 0;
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
      int32_t rc = call(s);

      if (rc != s->rc) {
        fprintf(stderr, "  FAIL [%s] step %u: %s returned %ld, expected %ld\n", c->name,
                (unsigned)(i + 1U), s->call, (long)rc, (long)s->rc);
        h_tests_fail++;
      }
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
