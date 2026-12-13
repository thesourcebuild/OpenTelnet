/**
 * @file example_session.c
 * @brief The example servers' session (see example_session.h).
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "example_session.h"

/** @brief The character sets the session offers, most preferred first. */
static const char *const s_charsets[] = {"UTF-8", "US-ASCII"};

static const char s_greeting[] =
    "OpenTelnet example server.\r\n"
    "Type a line: 'info' shows what your terminal told the server, 'quit' ends.\r\n";

static void session_on_event(otelnet_t *t, const otelnet_event_t *ev, void *ctx);
static void session_ttype(example_session_t *s, otelnet_t *t, const otelnet_event_t *ev);
static void session_env(example_session_t *s, const otelnet_event_t *ev);
static void session_option(example_session_t *s, otelnet_t *t, const otelnet_event_t *ev);
static void session_command(example_session_t *s, uint8_t cmd);
static void session_echo(otelnet_t *t, bool on);
static void session_key(example_session_t *s, uint8_t b);
static void session_erase(example_session_t *s, bool echo);
static void session_line(example_session_t *s);
static void session_info(example_session_t *s);
static void session_say(example_session_t *s, const char *text);
static void session_keep(char *dst, size_t size, const uint8_t *text, size_t len);

int8_t example_session_start(example_session_t *s, const otelnet_io_t *io, example_print_fn print,
                             void *print_ctx, example_now_fn now_ms, const char *prefix) {
  int8_t rc = OTELNET_ERR;

  if (s != NULL && io != NULL && print != NULL && now_ms != NULL) {
    example_port_t port = example_comport_memory();
    example_port_settings_t initial = example_comport_defaults();
    otelnet_mem_t mem;

    (void)memset(s, 0, sizeof(*s));
    mem.rx = s->rx;
    mem.rx_size = sizeof(s->rx);
    mem.sb = s->sb;
    mem.sb_size = sizeof(s->sb);
    mem.slots = s->slots;
    mem.slot_count = EXAMPLE_SESSION_SLOTS;
    example_log_init(&s->log, print, print_ctx, now_ms, prefix);
    s->linemode.mode = (uint8_t)(OTELNET_LM_MODE_EDIT | OTELNET_LM_MODE_TRAPSIG);
    s->linemode.slc = NULL; /* the client's characters */
    s->lflow.restart = OTELNET_LFLOW_RESTART_ANY;
    s->charset.names = s_charsets;
    s->charset.count = sizeof(s_charsets) / sizeof(s_charsets[0]);
    example_comport_init(&s->comport, &port, &initial, "OpenTelnet example server");

    if (otelnet_server_init(&s->srv, io, &mem) == OTELNET_OK) {
      otelnet_t *t = &s->srv.t;
      const uint8_t both = (uint8_t)(OTELNET_POLICY_LOCAL | OTELNET_POLICY_REMOTE);
      bool ok;

      /* The line editor's own keys for erase-character and erase-line. */
      otelnet_server_map_ec_el(&s->srv, 0x08U, 0x15U);
      ok = (otelnet_use(t, &otelnet_opt_binary, NULL, both) == OTELNET_OK) &&
           (otelnet_use(t, &otelnet_opt_ttype, NULL, OTELNET_POLICY_REMOTE) == OTELNET_OK) &&
           (otelnet_use(t, &otelnet_opt_tspeed, NULL, OTELNET_POLICY_REMOTE) == OTELNET_OK) &&
           (otelnet_use(t, &otelnet_opt_xdisploc, NULL, OTELNET_POLICY_REMOTE) == OTELNET_OK) &&
           (otelnet_use(t, &otelnet_opt_new_environ, NULL, OTELNET_POLICY_REMOTE) == OTELNET_OK) &&
           (otelnet_use(t, &otelnet_opt_environ, &s->old_environ, OTELNET_POLICY_REMOTE) ==
            OTELNET_OK) &&
           (otelnet_use(t, &otelnet_opt_linemode, &s->linemode, OTELNET_POLICY_REMOTE) ==
            OTELNET_OK) &&
           (otelnet_use(t, &otelnet_opt_lflow, &s->lflow, OTELNET_POLICY_REMOTE) == OTELNET_OK) &&
           (otelnet_use(t, &otelnet_opt_charset, &s->charset, both) == OTELNET_OK) &&
           (otelnet_use(t, &otelnet_opt_comport, &s->comport_state, OTELNET_POLICY_REMOTE) ==
            OTELNET_OK);
      otelnet_set_handler(t, session_on_event, s);
      /* The offer, then what the server would like to know; COM-PORT waits for the client's
       * WILL (RFC 2217). */
      ok = ok && (otelnet_server_negotiate(&s->srv) == OTELNET_OK) &&
           (otelnet_request_remote(t, OTELNET_OPT_TTYPE, true) == OTELNET_OK) &&
           (otelnet_request_remote(t, OTELNET_OPT_TSPEED, true) == OTELNET_OK) &&
           (otelnet_request_remote(t, OTELNET_OPT_XDISPLOC, true) == OTELNET_OK) &&
           (otelnet_request_remote(t, OTELNET_OPT_NEW_ENVIRON, true) == OTELNET_OK) &&
           (otelnet_request_remote(t, OTELNET_OPT_LINEMODE, true) == OTELNET_OK) &&
           (otelnet_request_remote(t, OTELNET_OPT_LFLOW, true) == OTELNET_OK) &&
           (otelnet_request_local(t, OTELNET_OPT_CHARSET, true) == OTELNET_OK);
      if (ok) {
        session_say(s, s_greeting);
        session_say(s, "> ");
        ok = !s->over && (otelnet_flush(t) == OTELNET_OK);
      }
      rc = ok ? OTELNET_OK : OTELNET_ERR;
    }
  }

  return rc;
}

int8_t example_session_poll(example_session_t *s) {
  int8_t rc = OTELNET_ERR;

  if (s != NULL && !s->over) {
    otelnet_t *t = &s->srv.t;
    int32_t a;

    example_log_poll(&s->log);
    a = otelnet_available(t);

    while (a == 1 && !s->over) {
      session_key(s, (uint8_t)otelnet_read(t));
      if (!s->over) {
        a = otelnet_available(t);
      }
    }
    if (!s->over && otelnet_flush(t) != OTELNET_OK) {
      s->over = true;
    }
    rc = (a >= 0 && !s->over) ? OTELNET_OK : OTELNET_ERR;
  }

  return rc;
}

/*---------------------------------------------------------------------------------------
 * Events (the connection's handler)
 *-------------------------------------------------------------------------------------*/

static void session_on_event(otelnet_t *t, const otelnet_event_t *ev, void *ctx) {
  example_session_t *s = (example_session_t *)ctx;

  example_log_event(&s->log, ev);
  switch (ev->type) {
  case OTELNET_EV_WINDOW:
    s->width = ev->window.width;
    s->height = ev->window.height;
    break;
  case OTELNET_EV_TTYPE:
    session_ttype(s, t, ev);
    break;
  case OTELNET_EV_TSPEED:
    s->have_speed = true;
    s->tx = ev->tspeed.tx;
    s->rx_speed = ev->tspeed.rx;
    break;
  case OTELNET_EV_XDISPLOC:
    session_keep(s->display, sizeof(s->display), ev->text.ptr, ev->text.len);
    break;
  case OTELNET_EV_CHARSET:
    session_keep(s->charset_name, sizeof(s->charset_name), ev->text.ptr, ev->text.len);
    break;
  case OTELNET_EV_ENVIRON:
    session_env(s, ev);
    break;
  case OTELNET_EV_OPTION:
    session_option(s, t, ev);
    break;
  case OTELNET_EV_LINEMODE:
    if (ev->linemode.what == OTELNET_LM_MODE) {
      /* With EDIT the client edits and echoes each line itself. */
      session_echo(t, (ev->linemode.mode & OTELNET_LM_MODE_EDIT) == 0U);
    }
    break;
  case OTELNET_EV_COMMAND:
    session_command(s, ev->command);
    break;
  case OTELNET_EV_COMPORT:
    example_comport_event(&s->comport, t, ev);
    break;
  default:
    break; /* logged only */
  }
}

/** @brief A terminal type: kept, and the next one asked for until a name repeats. */
static void session_ttype(example_session_t *s, otelnet_t *t, const otelnet_event_t *ev) {
  char name[EXAMPLE_SESSION_TEXT];
  bool more;

  session_keep(name, sizeof(name), ev->text.ptr, ev->text.len);
  /* RFC 1091: the last name sent twice ends the list; a client that starts again from the
   * top sends the first one again. */
  more = (s->ttypes == 0U) || ((strcmp(name, s->last_ttype) != 0) && (strcmp(name, s->ttype) != 0));
  if (s->ttypes == 0U) {
    (void)memcpy(s->ttype, name, sizeof(name));
  }
  (void)memcpy(s->last_ttype, name, sizeof(name));
  s->ttypes++;
  if (more && s->ttypes < EXAMPLE_SESSION_TTYPES) {
    (void)otelnet_ttype_request(t);
  }
}

/** @brief An environment variable: an IS starts the list again, an INFO changes one. */
static void session_env(example_session_t *s, const otelnet_event_t *ev) {
  if (ev->env.cmd == OTELNET_SB_IS && ev->env.index == 0U) {
    s->env_count = 0U;
  }
  if (ev->env.count > 0U) {
    char name[EXAMPLE_SESSION_TEXT];
    bool user = (ev->env.kind == OTELNET_ENV_USERVAR);
    size_t i = 0U;

    session_keep(name, sizeof(name), ev->env.name.ptr, ev->env.name.len);
    while (i < s->env_count && !((s->env[i].user == user) && (strcmp(s->env[i].name, name) == 0))) {
      i++;
    }
    if (i == s->env_count && s->env_count < EXAMPLE_SESSION_ENV) {
      s->env_count++;
    }
    if (i < s->env_count) {
      (void)memcpy(s->env[i].name, name, sizeof(name));
      s->env[i].user = user;
      s->env[i].defined = ev->env.has_value;
      session_keep(s->env[i].value, sizeof(s->env[i].value), ev->env.value.ptr,
                   ev->env.value.len);
    }
  }
}

/** @brief An option settled: the follow-ups it calls for. */
static void session_option(example_session_t *s, otelnet_t *t, const otelnet_event_t *ev) {
  (void)s;
  if (ev->option.code == OTELNET_OPT_NEW_ENVIRON && !ev->option.local && ev->option.refused) {
    /* An older client: the old ENVIRON (RFC 1408, with RFC 1571's rules). */
    (void)otelnet_request_remote(t, OTELNET_OPT_ENVIRON, true);
  } else if (ev->option.code == OTELNET_OPT_CHARSET && ev->option.local && ev->option.on) {
    (void)otelnet_charset_request(t);
  } else if (ev->option.code == OTELNET_OPT_LINEMODE && !ev->option.local && !ev->option.on) {
    session_echo(t, true); /* no more local editing */
  } else {
    /* Logged only. */
  }
}

/** @brief A command: IP and ABORT drop the line, EOF on an empty line ends the session. */
static void session_command(example_session_t *s, uint8_t cmd) {
  if (cmd == OTELNET_CMD_IP || cmd == OTELNET_CMD_ABORT) {
    s->line_len = 0U;
    session_say(s, "^C\r\n> ");
  } else if (cmd == OTELNET_CMD_EOF && s->line_len == 0U) {
    session_say(s, "Bye.\r\n");
    s->over = true;
  } else {
    /* BRK, SUSP, AO: logged only. */
  }
}

/** @brief Ask for our ECHO on or off, when it isn't already. */
static void session_echo(otelnet_t *t, bool on) {
  if (otelnet_local_enabled(t, OTELNET_OPT_ECHO) != on) {
    (void)otelnet_request_local(t, OTELNET_OPT_ECHO, on);
  }
}

/*---------------------------------------------------------------------------------------
 * The line editor
 *-------------------------------------------------------------------------------------*/

/** @brief One byte the client typed. */
static void session_key(example_session_t *s, uint8_t b) {
  bool echo = otelnet_local_enabled(&s->srv.t, OTELNET_OPT_ECHO);

  if (s->after_cr && (b == (uint8_t)'\n' || b == 0U)) {
    s->after_cr = false; /* the rest of CR LF */
  } else {
    s->after_cr = (b == (uint8_t)'\r');
    if (b == (uint8_t)'\r' || b == (uint8_t)'\n') {
      if (echo) {
        session_say(s, "\r\n");
      }
      session_line(s);
    } else if (b == 0x08U || b == 0x7FU) {
      session_erase(s, echo);
    } else if (b == 0x15U) {
      while (s->line_len > 0U) {
        session_erase(s, echo);
      }
    } else if (b == 0x03U) {
      session_command(s, OTELNET_CMD_IP);
    } else if (b == 0x04U) {
      session_command(s, OTELNET_CMD_EOF);
    } else if (b >= 0x20U && s->line_len < EXAMPLE_SESSION_LINE) {
      s->line[s->line_len] = (char)b;
      s->line_len++;
      if (echo && otelnet_write(&s->srv.t, &b, 1U) < 0) {
        s->over = true;
      }
    } else {
      /* Another control character, or a full line: ignored. */
    }
  }
}

/** @brief Erase the last character typed (a UTF-8 character's bytes all go). */
static void session_erase(example_session_t *s, bool echo) {
  if (s->line_len > 0U) {
    s->line_len--;
    while (s->line_len > 0U && ((uint8_t)s->line[s->line_len] & 0xC0U) == 0x80U) {
      s->line_len--;
    }
    if (echo) {
      session_say(s, "\b \b");
    }
  }
}

/** @brief A line is complete. */
static void session_line(example_session_t *s) {
  s->line[s->line_len] = '\0';
  if (strcmp(s->line, "quit") == 0) {
    session_say(s, "Bye.\r\n");
    s->over = true;
  } else if (strcmp(s->line, "info") == 0) {
    session_info(s);
    session_say(s, "> ");
  } else if (s->line_len > 0U) {
    session_say(s, "You typed: ");
    if (otelnet_write(&s->srv.t, (const uint8_t *)s->line, s->line_len) < 0) {
      s->over = true;
    }
    session_say(s, "\r\n> ");
  } else {
    session_say(s, "> ");
  }
  s->line_len = 0U;
}

/** @brief What the client's terminal told the server. */
static void session_info(example_session_t *s) {
  const otelnet_t *t = &s->srv.t;
  char text[2U * EXAMPLE_SESSION_TEXT + 32U];

  if (s->width != 0U || s->height != 0U) {
    (void)snprintf(text, sizeof(text), "Window:         %ux%u\r\n", (unsigned)s->width,
                   (unsigned)s->height);
  } else {
    (void)snprintf(text, sizeof(text), "Window:         unknown\r\n");
  }
  session_say(s, text);
  (void)snprintf(text, sizeof(text), "Terminal type:  %s (%u sent)\r\n",
                 (s->ttypes > 0U) ? s->ttype : "unknown", (unsigned)s->ttypes);
  session_say(s, text);
  if (s->have_speed) {
    (void)snprintf(text, sizeof(text), "Terminal speed: %lu,%lu\r\n", (unsigned long)s->tx,
                   (unsigned long)s->rx_speed);
  } else {
    (void)snprintf(text, sizeof(text), "Terminal speed: unknown\r\n");
  }
  session_say(s, text);
  (void)snprintf(text, sizeof(text), "X display:      %s\r\n",
                 (s->display[0] != '\0') ? s->display : "unknown");
  session_say(s, text);
  (void)snprintf(text, sizeof(text), "Character set:  %s\r\n",
                 (s->charset_name[0] != '\0') ? s->charset_name : "not agreed");
  session_say(s, text);
  (void)snprintf(text, sizeof(text), "Line mode:      %s\r\n",
                 !otelnet_remote_enabled(t, OTELNET_OPT_LINEMODE)
                     ? "off"
                     : (((otelnet_linemode_mode(t) & OTELNET_LM_MODE_EDIT) != 0U) ? "on, EDIT"
                                                                                  : "on"));
  session_say(s, text);
  (void)snprintf(text, sizeof(text), "Binary:         %s, %s\r\n",
                 otelnet_remote_enabled(t, OTELNET_OPT_BINARY) ? "from you" : "not from you",
                 otelnet_local_enabled(t, OTELNET_OPT_BINARY) ? "to you" : "not to you");
  session_say(s, text);
  (void)snprintf(text, sizeof(text), "Environment:    %lu variables\r\n",
                 (unsigned long)s->env_count);
  session_say(s, text);
  for (size_t i = 0U; i < s->env_count; i++) {
    (void)snprintf(text, sizeof(text), "  %s%s%s%s\r\n", s->env[i].user ? "(user) " : "",
                   s->env[i].name, s->env[i].defined ? "=" : " (undefined)",
                   s->env[i].defined ? s->env[i].value : "");
    session_say(s, text);
  }
}

/** @brief Send text to the client; a failed send ends the session. */
static void session_say(example_session_t *s, const char *text) {
  if (!s->over && otelnet_write(&s->srv.t, (const uint8_t *)text, strlen(text)) < 0) {
    s->over = true;
  }
}

/** @brief Keep peer text, printable (example_text()). */
static void session_keep(char *dst, size_t size, const uint8_t *text, size_t len) {
  dst[0] = '\0';
  (void)example_text(dst, size, text, len);
}
