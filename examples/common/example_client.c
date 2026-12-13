/**
 * @file example_client.c
 * @brief The example clients' session (see example_client.h).
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "example_client.h"

/** @brief The character sets the client offers. */
static const char *const s_charsets[] = {"UTF-8"};

/** @brief The commands sent as they are, by name. */
static const struct {
  const char *name;
  uint8_t cmd;
} s_commands[] = {
    {"ayt", OTELNET_CMD_AYT},   {"ip", OTELNET_CMD_IP},       {"brk", OTELNET_CMD_BRK},
    {"ao", OTELNET_CMD_AO},     {"eof", OTELNET_CMD_EOF},     {"susp", OTELNET_CMD_SUSP},
    {"abort", OTELNET_CMD_ABORT}, {"nop", OTELNET_CMD_NOP},   {"ec", OTELNET_CMD_EC},
    {"el", OTELNET_CMD_EL},
};

/** @brief A COM-PORT setting by name: its command, and its words' values ("on" ...). */
static const struct {
  const char *name;
  uint8_t command;
  const char *words[5];
  uint8_t values[5];
} s_settings[] = {
    {"parity", OTELNET_CPC_SET_PARITY, {"none", "odd", "even", "mark", "space"}, {1U, 2U, 3U, 4U, 5U}},
    {"stop", OTELNET_CPC_SET_STOPSIZE, {"1", "2", "1.5", NULL, NULL}, {1U, 2U, 3U, 0U, 0U}},
    {"flow", OTELNET_CPC_SET_CONTROL, {"none", "xon", "hw", NULL, NULL}, {1U, 2U, 3U, 0U, 0U}},
    {"break", OTELNET_CPC_SET_CONTROL, {"on", "off", NULL, NULL, NULL}, {5U, 6U, 0U, 0U, 0U}},
    {"dtr", OTELNET_CPC_SET_CONTROL, {"on", "off", NULL, NULL, NULL}, {8U, 9U, 0U, 0U, 0U}},
    {"rts", OTELNET_CPC_SET_CONTROL, {"on", "off", NULL, NULL, NULL}, {11U, 12U, 0U, 0U, 0U}},
    {"purge", OTELNET_CPC_PURGE_DATA, {"in", "out", "both", NULL, NULL}, {1U, 2U, 3U, 0U, 0U}},
};

/** @brief The request value of each SET-CONTROL setting above (0: asks the flow control). */
static const uint8_t s_control_requests[] = {0U, 0U, 0U, 4U, 7U, 10U, 0U};

static const char s_help[] =
    "Commands: ayt ip brk ao eof susp abort nop ec el | tm | status | quit\r\n"
    "COM-PORT: baud [n] | data [n] | parity [none|odd|even|mark|space] | stop [1|2|1.5]\r\n"
    "          flow [none|xon|hw] | break|dtr|rts [on|off] | purge in|out|both | signature\r\n"
    "An empty line goes back to the session.\r\n";

static void client_on_event(otelnet_t *t, const otelnet_event_t *ev, void *ctx);
static void client_print(void *ctx, const char *line);
static void client_show(example_client_t *c, const char *text);
static void client_output(example_client_t *c);
static void client_key(example_client_t *c, uint8_t k);
static void client_line_key(example_client_t *c, uint8_t k);
static void client_enter_line(example_client_t *c);
static void client_command_key(example_client_t *c, uint8_t k);
static void client_run(example_client_t *c);
static int8_t client_setting(example_client_t *c, const char *word, const char *arg);
static bool client_number(const char *s, uint32_t *out);

int8_t example_client_start(example_client_t *c, const otelnet_io_t *io,
                            const example_console_t *console,
                            const example_client_config_t *config, example_now_fn now_ms) {
  int8_t rc = OTELNET_ERR;

  if (c != NULL && io != NULL && console != NULL && config != NULL && now_ms != NULL) {
    otelnet_mem_t mem;

    (void)memset(c, 0, sizeof(*c));
    mem.rx = c->rx;
    mem.rx_size = sizeof(c->rx);
    mem.sb = c->sb;
    mem.sb_size = sizeof(c->sb);
    mem.slots = c->slots;
    mem.slot_count = EXAMPLE_CLIENT_SLOTS;
    c->console = *console;
    c->verbose = config->verbose;
    example_log_init(&c->log, client_print, c, now_ms, NULL);
    c->ttype_names[0] = (config->term != NULL) ? config->term : "UNKNOWN";
    c->ttype.names = c->ttype_names;
    c->ttype.count = 1U;
    c->tspeed.tx = config->speed;
    c->tspeed.rx = config->speed;
    if (config->user != NULL) {
      c->env_vars[0].kind = OTELNET_ENV_VAR;
      c->env_vars[0].name.ptr = (const uint8_t *)"USER";
      c->env_vars[0].name.len = 4U;
      c->env_vars[0].value.ptr = (const uint8_t *)config->user;
      c->env_vars[0].value.len = strlen(config->user);
      c->env_vars[0].undefined = false;
      c->env_state.vars = c->env_vars;
      c->env_state.count = 1U;
    }
    c->linemode.slc = NULL; /* the server's characters */
    c->lflow.restart = OTELNET_LFLOW_RESTART_ANY;
    c->charset.names = s_charsets;
    c->charset.count = sizeof(s_charsets) / sizeof(s_charsets[0]);

    if (otelnet_client_init(&c->cli, io, &mem) == OTELNET_OK) {
      otelnet_t *t = &c->cli.t;
      const uint8_t both = (uint8_t)(OTELNET_POLICY_LOCAL | OTELNET_POLICY_REMOTE);
      bool ok = (otelnet_use(t, &otelnet_opt_binary, NULL, both) == OTELNET_OK) &&
                (otelnet_use(t, &otelnet_opt_ttype, &c->ttype, OTELNET_POLICY_LOCAL) == OTELNET_OK) &&
                (otelnet_use(t, &otelnet_opt_new_environ, &c->env_state, OTELNET_POLICY_LOCAL) ==
                 OTELNET_OK) &&
                (otelnet_use(t, &otelnet_opt_linemode, &c->linemode, OTELNET_POLICY_LOCAL) ==
                 OTELNET_OK) &&
                (otelnet_use(t, &otelnet_opt_lflow, &c->lflow, OTELNET_POLICY_LOCAL) == OTELNET_OK) &&
                (otelnet_use(t, &otelnet_opt_charset, &c->charset, both) == OTELNET_OK);

      if (ok && config->width != 0U) {
        ok = (otelnet_use(t, &otelnet_opt_naws, &c->naws, OTELNET_POLICY_LOCAL) == OTELNET_OK) &&
             (otelnet_client_set_window(&c->cli, config->width, config->height) == OTELNET_OK);
      }
      if (ok && config->speed != 0U) {
        ok = (otelnet_use(t, &otelnet_opt_tspeed, &c->tspeed, OTELNET_POLICY_LOCAL) == OTELNET_OK);
      }
      if (ok && config->comport) {
        ok = (otelnet_use(t, &otelnet_opt_comport, NULL, OTELNET_POLICY_LOCAL) == OTELNET_OK);
      }
      otelnet_set_sb_while_asked(t, config->sb_while_asked);
      otelnet_set_handler(t, client_on_event, c);
      ok = ok && (otelnet_client_negotiate(&c->cli) == OTELNET_OK);
      rc = ok ? OTELNET_OK : OTELNET_ERR;
    }
  }

  return rc;
}

void example_client_set_window(example_client_t *c, uint16_t width, uint16_t height) {
  if (c != NULL && !c->over && otelnet_client_set_window(&c->cli, width, height) != OTELNET_OK &&
      otelnet_remote_enabled(&c->cli.t, OTELNET_OPT_NAWS)) {
    c->over = true;
  }
}

int8_t example_client_poll(example_client_t *c) {
  int8_t rc = OTELNET_ERR;

  if (c != NULL && !c->over) {
    example_log_poll(&c->log);
    client_output(c);
    if (!c->over) {
      int32_t k = c->console.read_key(c->console.ctx);

      while (k >= 0 && !c->over) {
        client_key(c, (uint8_t)k);
        if (!c->over) {
          k = c->console.read_key(c->console.ctx);
        }
      }
    }
    rc = c->over ? OTELNET_ERR : OTELNET_OK;
  }

  return rc;
}

/*---------------------------------------------------------------------------------------
 * Events and output
 *-------------------------------------------------------------------------------------*/

/** @brief Every event in verbose mode; otherwise the answers to the user's commands. */
static void client_on_event(otelnet_t *t, const otelnet_event_t *ev, void *ctx) {
  example_client_t *c = (example_client_t *)ctx;

  (void)t;
  if (c->verbose || ev->type == OTELNET_EV_TIMING_MARK || ev->type == OTELNET_EV_STATUS ||
      ev->type == OTELNET_EV_COMPORT || ev->type == OTELNET_EV_LFLOW) {
    example_log_event(&c->log, ev);
  }
}

/** @brief An event line, on a line of its own. */
static void client_print(void *ctx, const char *line) {
  example_client_t *c = (example_client_t *)ctx;

  client_show(c, "\r\n[");
  client_show(c, line);
  client_show(c, "]\r\n");
}

static void client_show(example_client_t *c, const char *text) {
  c->console.write(c->console.ctx, (const uint8_t *)text, strlen(text));
}

/** @brief What the server sent, to the console. */
static void client_output(example_client_t *c) {
  otelnet_t *t = &c->cli.t;
  uint8_t buf[128];
  int32_t n;

  do {
    n = otelnet_read_into(t, buf, sizeof(buf));
    if (n > 0) {
      c->console.write(c->console.ctx, buf, (size_t)n);
    }
  } while (n > 0 || (n == 0 && otelnet_pending(t)));
  if (n < 0) {
    client_show(c, "\r\n[Connection closed]\r\n");
    c->over = true;
  }
}

/*---------------------------------------------------------------------------------------
 * Keys
 *-------------------------------------------------------------------------------------*/

static void client_key(example_client_t *c, uint8_t k) {
  if (c->commanding) {
    client_command_key(c, k);
  } else if (k == EXAMPLE_CLIENT_ESCAPE) {
    c->commanding = true;
    c->command_len = 0U;
    client_show(c, "\r\ntelnet> ");
  } else if (otelnet_client_line_mode(&c->cli)) {
    client_line_key(c, k);
  } else if (otelnet_client_send_key(&c->cli, k) != OTELNET_OK) {
    c->over = true;
  } else if (otelnet_client_local_echo(&c->cli)) {
    client_show(c, (k == (uint8_t)'\r') ? "\r\n" : "");
    if (k >= 0x20U && k != 0x7FU) {
      c->console.write(c->console.ctx, &k, 1U);
    }
  } else {
    /* The server echoes. */
  }
}

/** @brief A key in line mode: edited here, sent a line at a time. */
static void client_line_key(example_client_t *c, uint8_t k) {
  otelnet_t *t = &c->cli.t;
  bool echo = otelnet_client_local_echo(&c->cli);
  bool after_cr = c->after_cr;

  c->after_cr = (k == (uint8_t)'\r');
  if (after_cr && k == (uint8_t)'\n') {
    /* The rest of CR LF. */
  } else if (otelnet_linemode_trap(t, k, NULL) != 0U) {
    /* LINEMODE's TRAPSIG: the key goes as its command, and the line is dropped. */
    c->line_len = 0U;
    if (otelnet_client_send_key(&c->cli, k) != OTELNET_OK) {
      c->over = true;
    }
    client_show(c, echo ? "\r\n" : "");
  } else if (k == (uint8_t)'\r' || k == (uint8_t)'\n') {
    client_show(c, echo ? "\r\n" : "");
    client_enter_line(c);
  } else if (k == 0x08U || k == 0x7FU) {
    if (c->line_len > 0U) {
      c->line_len--;
      while (c->line_len > 0U && (c->line[c->line_len] & 0xC0U) == 0x80U) {
        c->line_len--;
      }
      client_show(c, echo ? "\b \b" : "");
    }
  } else if (k == 0x15U) {
    for (; c->line_len > 0U; c->line_len--) {
      client_show(c, echo ? "\b \b" : "");
    }
  } else if (otelnet_linemode_forwards(t, k)) {
    /* A forward character: what is typed so far goes now, without a line end. */
    if (otelnet_write(t, c->line, c->line_len) < 0 || otelnet_write(t, &k, 1U) < 0 ||
        otelnet_flush(t) != OTELNET_OK) {
      c->over = true;
    }
    c->line_len = 0U;
  } else if ((k >= 0x20U || k == (uint8_t)'\t') && c->line_len < EXAMPLE_CLIENT_LINE) {
    c->line[c->line_len] = k;
    c->line_len++;
    if (echo) {
      c->console.write(c->console.ctx, &k, 1U);
    }
  } else if (k < 0x20U && otelnet_client_send_key(&c->cli, k) != OTELNET_OK) {
    c->over = true; /* a control key the line editor doesn't take: sent as it is */
  } else {
    /* A full line. */
  }
}

static void client_enter_line(example_client_t *c) {
  if (otelnet_client_send_line(&c->cli, c->line, c->line_len) != OTELNET_OK) {
    c->over = true;
  }
  c->line_len = 0U;
}

/*---------------------------------------------------------------------------------------
 * The telnet> prompt
 *-------------------------------------------------------------------------------------*/

static void client_command_key(example_client_t *c, uint8_t k) {
  if (k == (uint8_t)'\r' || k == (uint8_t)'\n') {
    client_show(c, "\r\n");
    c->command[c->command_len] = '\0';
    c->commanding = false;
    client_run(c);
  } else if (k == 0x08U || k == 0x7FU) {
    if (c->command_len > 0U) {
      c->command_len--;
      client_show(c, "\b \b");
    }
  } else if (k == 0x03U || k == EXAMPLE_CLIENT_ESCAPE) {
    c->commanding = false;
    client_show(c, "\r\n");
  } else if (k >= 0x20U && k < 0x7FU && c->command_len < EXAMPLE_CLIENT_COMMAND) {
    c->command[c->command_len] = (char)k;
    c->command_len++;
    c->console.write(c->console.ctx, &k, 1U);
  } else {
    /* Not taken at the prompt. */
  }
}

/** @brief Run the command typed at the prompt. */
static void client_run(example_client_t *c) {
  otelnet_t *t = &c->cli.t;
  char *arg = strchr(c->command, ' ');
  const char *word = c->command;
  int8_t rc = OTELNET_OK;
  bool known = false;

  if (arg != NULL) {
    *arg = '\0';
    arg++;
  }
  for (size_t i = 0U; i < sizeof(s_commands) / sizeof(s_commands[0]) && !known; i++) {
    if (strcmp(word, s_commands[i].name) == 0) {
      known = true;
      rc = otelnet_client_send_command(&c->cli, s_commands[i].cmd);
    }
  }
  if (known) {
    /* Sent. */
  } else if (word[0] == '\0') {
    known = true; /* back to the session */
  } else if (strcmp(word, "quit") == 0 || strcmp(word, "close") == 0) {
    known = true;
    c->over = true;
  } else if (strcmp(word, "help") == 0 || strcmp(word, "?") == 0) {
    known = true;
    client_show(c, s_help);
  } else if (strcmp(word, "tm") == 0) {
    known = true;
    rc = otelnet_send_timing_mark(t);
  } else if (strcmp(word, "status") == 0) {
    known = true;
    if (otelnet_remote_enabled(t, OTELNET_OPT_STATUS)) {
      rc = otelnet_status_request(t);
    } else {
      /* The answer comes once the server agrees (DO STATUS); then ask again. */
      rc = otelnet_request_remote(t, OTELNET_OPT_STATUS, true);
      client_show(c, "STATUS asked for: try again once the server agrees.\r\n");
    }
  } else {
    known = true;
    rc = client_setting(c, word, (arg != NULL) ? arg : "");
    if (rc == OTELNET_ERR && !otelnet_local_enabled(t, OTELNET_OPT_COM_PORT)) {
      client_show(c, "Unknown command, or COM-PORT is off (help lists the commands).\r\n");
      rc = OTELNET_OK;
    }
  }
  if (known && rc != OTELNET_OK) {
    client_show(c, "Not sent.\r\n");
  }
}

/**
 * @brief A COM-PORT setting: "baud [n]", "data [n]", one of s_settings with a word, or
 *        "signature"; without a value, the current setting is asked for.
 * @return @c OTELNET_OK when sent, or @c OTELNET_ERR (unknown, or COM-PORT off).
 */
static int8_t client_setting(example_client_t *c, const char *word, const char *arg) {
  otelnet_t *t = &c->cli.t;
  int8_t rc = OTELNET_ERR;
  uint32_t value = 0U;

  if (strcmp(word, "signature") == 0) {
    rc = otelnet_comport_signature(t, NULL, 0U);
  } else if (strcmp(word, "baud") == 0 || strcmp(word, "data") == 0) {
    if (arg[0] == '\0' || client_number(arg, &value)) {
      rc = otelnet_comport_send(t, (word[0] == 'b') ? OTELNET_CPC_SET_BAUDRATE : OTELNET_CPC_SET_DATASIZE,
                                value);
    }
  } else {
    for (size_t i = 0U; i < sizeof(s_settings) / sizeof(s_settings[0]) && rc == OTELNET_ERR; i++) {
      if (strcmp(word, s_settings[i].name) == 0) {
        bool found = (arg[0] == '\0');

        value = s_control_requests[i]; /* no word: ask */
        for (size_t w = 0U; w < 5U && s_settings[i].words[w] != NULL && !found; w++) {
          if (strcmp(arg, s_settings[i].words[w]) == 0) {
            found = true;
            value = s_settings[i].values[w];
          }
        }
        if (found && (value != 0U || s_settings[i].command != OTELNET_CPC_PURGE_DATA)) {
          rc = otelnet_comport_send(t, s_settings[i].command, value);
        }
      }
    }
  }

  return rc;
}

/** @brief A decimal number of at most 4294967295. */
static bool client_number(const char *s, uint32_t *out) {
  uint64_t n = 0U;
  bool ok = (s[0] != '\0');

  for (size_t i = 0U; s[i] != '\0' && ok; i++) {
    ok = (s[i] >= '0') && (s[i] <= '9');
    n = (n * 10U) + (uint64_t)(uint8_t)(s[i] - '0');
    ok = ok && (n <= 0xFFFFFFFFU);
  }
  if (ok) {
    *out = (uint32_t)n;
  }

  return ok;
}
