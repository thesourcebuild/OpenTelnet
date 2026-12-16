/**
 * @file fuzz_decoder.c
 * @brief The decoder's fuzz target (libFuzzer's LLVMFuzzerTestOneInput): whatever a peer
 *        sends, through a connection with every option registered on both sides, as a bare
 *        connection, a server or a client, read byte by byte or in blocks, with a handler
 *        that sends, negotiates and ends from inside events. Built with AddressSanitizer and
 *        UndefinedBehaviorSanitizer (CMake OTELNET_SANITIZE, OTELNET_FUZZ); after each call it
 *        checks the connection's bounds, and that the decoder makes progress, and aborts when
 *        either is broken.
 *
 * The input: FUZZ_CONFIG bytes choose the setup, and the rest is the peer's stream.
 *   [0] bits 0-1  the role: 0 bare, 1 server, 2 client, 3 server
 *       bit 2     text input (otelnet_set_text_input())
 *       bit 3     subnegotiations for an asked side (otelnet_set_sb_while_asked())
 *       bit 4     read with otelnet_read_into(), else otelnet_available() / otelnet_read()
 *       bit 5     the handler acts: writes, commands, requests, subnegotiations, an end
 *       bit 6     the peer's connection goes once its stream is taken (recv < 0)
 *       bit 7     the role's offer first; a server also maps EC/EL and answers AYT
 *   [1] the bytes recv gives at a time (0: as many as fit)
 *   [2] the send that fails, counted from 1 (0: none fails)
 *   [3] the subnegotiation give-up bound: the buffer plus 8 bytes per step (0: the default)
 *   [4] the handler's first choice of action
 *
 * tests/fuzz/fuzz_replay.c runs this without libFuzzer (any compiler), for ctest.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "otelnet.h"

/** @brief Configuration bytes at the start of an input. */
#define FUZZ_CONFIG 5U

#define FUZZ_RX    64U  /**< Receive buffer: small, so input is taken in many receives. */
#define FUZZ_SB    128U /**< Subnegotiation buffer (LINEMODE needs 92). */
#define FUZZ_SLOTS 20U  /**< Option table: every option. */
#define FUZZ_READ  48U  /**< otelnet_read_into()'s buffer. */

/** @brief The parser's last state (otelnet_core.c's OTELNET_ST_SB_IAC). */
#define FUZZ_STATE_MAX 4U

/** @brief libFuzzer's entry point (no header declares it). */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

/*=======================================================================================
 * One input's state
 *=======================================================================================*/

static uint8_t s_rx[FUZZ_RX];
static uint8_t s_sb[FUZZ_SB];
static otelnet_slot_t s_slots[FUZZ_SLOTS];
static otelnet_server_t s_srv;
static otelnet_client_t s_cli;
static otelnet_t s_bare;
static otelnet_t *s_t;

/** The peer's stream and how it arrives. */
static const uint8_t *s_in;
static size_t s_in_len;
static size_t s_in_pos;
static size_t s_chunk;
static bool s_gone;

/** The sends, the one that fails, and where each send's bytes are copied (so the sanitizer
 *  checks that every byte given to send is there to read). */
static uint32_t s_sends;
static uint32_t s_fail_at;
static uint8_t s_sink[64];

/** The handler. */
static bool s_acting;
static uint32_t s_action;

/** The options that carry state. */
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

/*=======================================================================================
 * The port
 *=======================================================================================*/

static int32_t fuzz_recv(void *ctx, uint8_t *buf, size_t max) {
  int32_t rc = 0;

  (void)ctx;
  if (s_in_pos < s_in_len) {
    size_t n = s_in_len - s_in_pos;

    if (s_chunk > 0U && n > s_chunk) {
      n = s_chunk;
    }
    if (n > max) {
      n = max;
    }
    (void)memcpy(buf, &s_in[s_in_pos], n);
    s_in_pos += n;
    rc = (int32_t)n;
  } else if (s_gone) {
    rc = -1;
  } else {
    /* Nothing more yet. */
  }

  return rc;
}

static int32_t fuzz_send(void *ctx, const uint8_t *buf, size_t len) {
  int32_t rc = (int32_t)len;

  (void)ctx;
  s_sends++;
  if (s_fail_at != 0U && s_sends == s_fail_at) {
    rc = -1;
  } else {
    for (size_t done = 0U; done < len; done += sizeof(s_sink)) {
      size_t n = ((len - done) < sizeof(s_sink)) ? (len - done) : sizeof(s_sink);

      (void)memcpy(s_sink, &buf[done], n);
    }
  }

  return rc;
}

static int32_t fuzz_flush(void *ctx) {
  (void)ctx;
  return 0;
}

/*=======================================================================================
 * Checks
 *=======================================================================================*/

/** @brief The connection's bounds between calls; abort when one is broken. */
static void fuzz_check(const otelnet_t *t) {
  if (t->rx_len > FUZZ_RX || t->rx_pos > t->rx_len || t->state > FUZZ_STATE_MAX ||
      t->sb_len > FUZZ_SB || t->slots_used > FUZZ_SLOTS || t->in_handler || t->tx_len != 0U ||
      t->data > 0xFF || t->data < -1) {
    abort();
  }
}

/*=======================================================================================
 * The handler
 *=======================================================================================*/

/** @brief An action from inside an event, as an application may take one. */
static void fuzz_act(otelnet_t *t, const otelnet_event_t *ev) {
  static const uint8_t text[] = {'a', '\r', 0xFFU, '\n', 'b'};
  static const uint8_t mask[] = {0x00U, 0x24U, 0xFFU};
  static const otelnet_env_var_t ask[] = {
      {OTELNET_ENV_VAR, {(const uint8_t *)"USER", 4U}, {NULL, 0U}, false},
  };
  uint8_t code = (ev->type == OTELNET_EV_OPTION) ? ev->option.code : (uint8_t)OTELNET_OPT_ECHO;

  static const char *const zmp[] = {"zmp.time", "2026-12-17 10:00:00", ""};

  switch (s_action % 26U) {
  case 0U:
    (void)otelnet_write(t, text, sizeof(text));
    break;
  case 1U:
    (void)otelnet_write_text(t, text, sizeof(text));
    break;
  case 2U:
    (void)otelnet_send_command(t, OTELNET_CMD_NOP);
    break;
  case 3U:
    (void)otelnet_request_local(t, code, !otelnet_local_enabled(t, code));
    break;
  case 4U:
    (void)otelnet_request_remote(t, code, !otelnet_remote_enabled(t, code));
    break;
  case 5U:
    (void)otelnet_send_timing_mark(t);
    break;
  case 6U:
    (void)otelnet_send_sb(t, 200U, text, sizeof(text));
    break;
  case 7U:
    /* The handler must not read: each refuses there */
    if (otelnet_available(t) != OTELNET_ERR || otelnet_read(t) != OTELNET_ERR) {
      abort();
    }
    break;
  case 8U:
    (void)otelnet_flush(t);
    break;
  case 9U:
    (void)otelnet_naws_set_window(t, 132U, 0xFFFFU);
    break;
  case 10U:
    (void)otelnet_ttype_request(t);
    break;
  case 11U:
    (void)otelnet_tspeed_request(t);
    break;
  case 12U:
    (void)otelnet_xdisploc_request(t);
    break;
  case 13U:
    (void)otelnet_environ_request(t, OTELNET_OPT_NEW_ENVIRON, ask, 1U);
    break;
  case 14U:
    (void)otelnet_charset_request(t);
    break;
  case 15U:
    (void)otelnet_status_request(t);
    break;
  case 16U:
    (void)otelnet_lflow_send(t, OTELNET_LFLOW_ON);
    break;
  case 17U:
    (void)otelnet_linemode_set_mode(t, OTELNET_LM_MODE_EDIT);
    break;
  case 18U:
    (void)otelnet_linemode_forwardmask(t, mask, sizeof(mask));
    break;
  case 19U:
    (void)otelnet_comport_send(t, OTELNET_CPC_SET_BAUDRATE, 115200U);
    break;
  case 20U:
    (void)otelnet_comport_signature(t, text, sizeof(text));
    break;
  case 21U:
    otelnet_set_text_input(t, !t->text_input);
    break;
  case 22U:
    otelnet_set_handler(t, NULL, NULL); /* takes effect from the next event */
    break;
  case 23U:
    (void)otelnet_gmcp_send(t, "Char.Vitals", text, sizeof(text));
    break;
  case 24U:
    (void)otelnet_zmp_send(t, zmp, 3U);
    break;
  default:
    otelnet_end(t);
    break;
  }
  s_action++;
}

/** @brief The MUD options' events hold together: ZMP's strings are argc and inside its data,
 *         a GMCP package isn't empty, an MSSP value's place is inside its table. */
static void fuzz_check_event(const otelnet_event_t *ev) {
  otelnet_bytes_t arg;

  if (ev->type == OTELNET_EV_ZMP) {
    for (size_t i = 0U; i < (size_t)ev->zmp.argc; i++) {
      if (!otelnet_zmp_arg(ev, i, &arg) || arg.ptr < ev->zmp.data.ptr ||
          arg.ptr + arg.len >= ev->zmp.data.ptr + ev->zmp.data.len) {
        abort();
      }
    }
    if (otelnet_zmp_arg(ev, ev->zmp.argc, &arg)) {
      abort();
    }
  } else if (ev->type == OTELNET_EV_GMCP) {
    if (ev->gmcp.package.len == 0U) {
      abort();
    }
  } else if (ev->type == OTELNET_EV_MSSP) {
    if (ev->mssp.index >= ev->mssp.count || ev->mssp.name.len == 0U) {
      abort();
    }
  } else {
    /* Checked through the connection's bounds. */
  }
}

static void fuzz_handler(otelnet_t *t, const otelnet_event_t *ev, void *ctx) {
  (void)ctx;
  if (!t->in_handler) {
    abort(); /* the handler runs inside a decoding call */
  }
  fuzz_check_event(ev);
  if (s_acting) {
    fuzz_act(t, ev);
  }
}

/*=======================================================================================
 * The setup
 *=======================================================================================*/

/** @brief Every option, both sides (TIMING-MARK one-shot); a role's own are refused. */
static void fuzz_options(otelnet_t *t) {
  static const char *const names[] = {"XTERM", "VT100"};
  static const char *const sets[] = {"UTF-8", "ISO-8859-1"};
  static const otelnet_env_var_t vars[] = {
      {OTELNET_ENV_VAR, {(const uint8_t *)"USER", 4U}, {(const uint8_t *)"joe", 3U}, false},
      {OTELNET_ENV_USERVAR, {(const uint8_t *)"X\001", 2U}, {(const uint8_t *)"\377", 1U}, false},
  };
  static const otelnet_mssp_var_t table[] = {{"NAME", "fuzz"}, {"PORT", "23"}, {"PORT", "4000"}};
  static const otelnet_slc_t slc[OTELNET_SLC_COUNT] = {
      {0U, 0U}, {0U, 0U}, {OTELNET_SLC_VALUE | OTELNET_SLC_FLUSHOUT, 3U}, {0U, 0U}, {0U, 0U},
      {0U, 0U}, {0U, 0U}, {OTELNET_SLC_CANTCHANGE, 4U}, {0U, 0U}, {OTELNET_SLC_VALUE, 127U},
  };
  const otelnet_option_t *const options[] = {
      &otelnet_opt_binary,  &otelnet_opt_echo,        &otelnet_opt_sga,     &otelnet_opt_status,
      &otelnet_opt_tm,      &otelnet_opt_ttype,       &otelnet_opt_eor,     &otelnet_opt_naws,
      &otelnet_opt_tspeed,  &otelnet_opt_lflow,       &otelnet_opt_linemode, &otelnet_opt_xdisploc,
      &otelnet_opt_environ, &otelnet_opt_new_environ, &otelnet_opt_charset, &otelnet_opt_comport,
      &otelnet_opt_mssp,    &otelnet_opt_gmcp,        &otelnet_opt_zmp,
  };
  void *const states[] = {NULL,       NULL,       NULL,      NULL,     NULL,        &s_ttype,
                          NULL,       &s_naws,    &s_tspeed, &s_lflow, &s_linemode, &s_xdisploc,
                          &s_env_old, &s_env_new, &s_charset, &s_comport, &s_mssp,
                          NULL,       NULL};

  (void)memset(&s_naws, 0, sizeof(s_naws));
  (void)memset(&s_ttype, 0, sizeof(s_ttype));
  s_ttype.names = names;
  s_ttype.count = 2U;
  (void)memset(&s_tspeed, 0, sizeof(s_tspeed));
  s_tspeed.tx = 38400U;
  s_tspeed.rx = 9600U;
  (void)memset(&s_xdisploc, 0, sizeof(s_xdisploc));
  s_xdisploc.display = "h:0";
  (void)memset(&s_env_new, 0, sizeof(s_env_new));
  s_env_new.vars = vars;
  s_env_new.count = 2U;
  s_env_old = s_env_new;
  (void)memset(&s_charset, 0, sizeof(s_charset));
  s_charset.names = sets;
  s_charset.count = 2U;
  (void)memset(&s_lflow, 0, sizeof(s_lflow));
  s_lflow.restart = OTELNET_LFLOW_RESTART_XON;
  (void)memset(&s_linemode, 0, sizeof(s_linemode));
  s_linemode.mode = OTELNET_LM_MODE_EDIT;
  s_linemode.slc = slc;
  (void)memset(&s_comport, 0, sizeof(s_comport));
  s_mssp.vars = table;
  s_mssp.count = sizeof(table) / sizeof(table[0]);
  for (size_t i = 0U; i < sizeof(options) / sizeof(options[0]); i++) {
    uint8_t policy = (options[i] == &otelnet_opt_tm)
                         ? OTELNET_POLICY_ONE_SHOT
                         : (uint8_t)(OTELNET_POLICY_LOCAL | OTELNET_POLICY_REMOTE);

    (void)otelnet_use(t, options[i], states[i], policy);
  }
}

/** @brief A connection set up as the configuration bytes say; NULL when it can't start. */
static otelnet_t *fuzz_open(const uint8_t *config) {
  static const uint8_t ayt[] = {'h', 'e', 'r', 'e', '\r', '\n'};
  const otelnet_mem_t mem = {s_rx, sizeof(s_rx), s_sb, sizeof(s_sb), s_slots, FUZZ_SLOTS};
  const otelnet_io_t io = {NULL, fuzz_recv, fuzz_send, fuzz_flush};
  uint8_t role = (uint8_t)(config[0] & 0x03U);
  bool offer = (config[0] & 0x80U) != 0U;
  otelnet_t *t = NULL;

  if (role == 2U) {
    if (otelnet_client_init(&s_cli, &io, &mem) == OTELNET_OK) {
      t = &s_cli.t;
    }
  } else if (role == 0U) {
    if (otelnet_init(&s_bare, &io, &mem) == OTELNET_OK) {
      t = &s_bare;
    }
  } else {
    if (otelnet_server_init(&s_srv, &io, &mem) == OTELNET_OK) {
      t = &s_srv.t;
      if (offer) {
        otelnet_server_map_ec_el(&s_srv, 0x08U, 0x15U);
        otelnet_server_set_ayt_answer(&s_srv, ayt, sizeof(ayt));
      }
    }
  }
  if (t != NULL) {
    fuzz_options(t);
    otelnet_set_handler(t, fuzz_handler, NULL);
    otelnet_set_text_input(t, (config[0] & 0x04U) != 0U);
    otelnet_set_sb_while_asked(t, (config[0] & 0x08U) != 0U);
    if (config[3] != 0U) {
      otelnet_set_sb_give_up(t, FUZZ_SB + 8U * (size_t)config[3]);
    }
    if (offer && role == 2U) {
      (void)otelnet_client_negotiate(&s_cli);
    } else if (offer && role != 0U) {
      (void)otelnet_server_negotiate(&s_srv);
    } else {
      /* No offer: the peer starts. */
    }
    fuzz_check(t);
  }

  return t;
}

/*=======================================================================================
 * The target
 *=======================================================================================*/

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size >= FUZZ_CONFIG) {
    bool read_into = (data[0] & 0x10U) != 0U;
    /* Each call takes input or gives data, so the input bounds the calls: past this the
     * decoder made no progress */
    size_t limit = 4U * size + 64U;
    bool stop = false;

    s_in = &data[FUZZ_CONFIG];
    s_in_len = size - FUZZ_CONFIG;
    s_in_pos = 0U;
    s_chunk = data[1];
    s_gone = (data[0] & 0x40U) != 0U;
    s_sends = 0U;
    s_fail_at = data[2];
    s_acting = (data[0] & 0x20U) != 0U;
    s_action = data[4];
    s_t = fuzz_open(data);
    while (s_t != NULL && !stop) {
      int32_t rc;

      if (limit == 0U) {
        abort();
      }
      limit--;
      if (read_into) {
        uint8_t buf[FUZZ_READ];

        rc = otelnet_read_into(s_t, buf, sizeof(buf));
        if (rc > (int32_t)sizeof(buf)) {
          abort();
        }
      } else {
        rc = otelnet_available(s_t);
        if (rc == 1 && (otelnet_read(s_t) < 0 || otelnet_read(s_t) != OTELNET_ERR)) {
          abort(); /* the byte found, once */
        }
      }
      fuzz_check(s_t);
      stop = (rc < 0) || (rc == 0 && s_in_pos >= s_in_len && !otelnet_pending(s_t));
    }
    if (s_t != NULL && s_t->ended &&
        (otelnet_available(s_t) != OTELNET_ERR || otelnet_write(s_t, data, 1U) != OTELNET_ERR)) {
      abort(); /* an ended connection refuses every call */
    }
  }

  return 0;
}
