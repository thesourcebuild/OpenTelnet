/**
 * @file server.ino
 * @brief OpenTelnet example on Arduino (ESP32 core 3.0 or later, Pico W / Pico 2 W with
 *        arduino-pico, UNO R4 WiFi): a Telnet server that runs one session at a time. A new
 *        client takes over once the session's client has gone; while it is there, others are
 *        turned away (otelnet_arduino_server_t).
 *
 * The session is a line echo with the options a terminal reports: NAWS, TTYPE, TSPEED,
 * XDISPLOC, NEW-ENVIRON (the old ENVIRON when it is refused), CHARSET, LFLOW, BINARY both ways,
 * and LINEMODE (the client then edits each line itself, and the server stops echoing). "info"
 * shows what the client's terminal told the server, "quit" ends. Every event is logged on
 * Serial (115200 baud), peer text with non-printable bytes as \xNN, at most EVENT_BURST event
 * lines a second (the rest counted and reported, so a flood of input can't stall the sketch on
 * Serial). Copy wifi_credentials.example.h to wifi_credentials.h, next to this sketch, and set
 * your network; then telnet <address> 2323.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <otelnet_arduino.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Your network, in a file git ignores: copy wifi_credentials.example.h to wifi_credentials.h. */
#if defined(__has_include)
#if !__has_include("wifi_credentials.h")
#error "Copy wifi_credentials.example.h to wifi_credentials.h and set your network"
#endif
#endif
#include "wifi_credentials.h"

#define EXAMPLE_PORT   2323
#define USB_WAIT_MS    3000UL /* how long setup() waits for a serial monitor */
#define TTYPES         16U    /* the most terminal types asked for */
#define INPUT_LINE_MAX       80U
#define TEXT_MAX       40U
#define EVENT_BURST    10U    /* the most event lines logged in one window */
#define EVENT_WINDOW_MS 1000UL /* the window of that rate limit */

static WiFiServer s_wifi_server(EXAMPLE_PORT);
static otelnet_arduino_server_t s_server;
static otelnet_arduino_conn_t s_conn;

/* The connection, its memory and its options' states. */
static otelnet_server_t s_srv;
static uint8_t s_rx[256];
static uint8_t s_sb[256];
static otelnet_slot_t s_slots[16]; /* the server's 5 and the session's 10 */
static otelnet_linemode_t s_linemode;
static otelnet_lflow_t s_lflow;
static otelnet_environ_t s_old_environ;
static const char *const s_charsets[] = {"UTF-8", "US-ASCII"};
static otelnet_charset_t s_charset;

/* What the client told the server. */
static uint16_t s_width;
static uint16_t s_height;
static char s_ttype[TEXT_MAX];
static char s_last_ttype[TEXT_MAX];
static uint8_t s_ttypes;
static uint8_t s_env_count;

/* The session. */
static bool s_session;
static bool s_over;
static char s_line[INPUT_LINE_MAX + 1U];
static size_t s_line_len;

/* The event lines' rate limit. */
static bool s_window_started;
static uint32_t s_window_ms;
static uint32_t s_window_lines;
static uint32_t s_skipped;

/** Print one line on Serial (printf-style: every core has vsnprintf, not all a printf). */
static void log_vline(const char *format, va_list args) {
  char line[128];

  (void)vsnprintf(line, sizeof(line), format, args);
  Serial.println(line);
}

/** A line of the sketch's own. */
static void log_line(const char *format, ...) {
  va_list args;

  va_start(args, format);
  log_vline(format, args);
  va_end(args);
}

/** A new window once the last is over: report the event lines it didn't show. */
static void log_poll(void) {
  uint32_t now = (uint32_t)millis();

  if (!s_window_started || (uint32_t)(now - s_window_ms) >= EVENT_WINDOW_MS) {
    if (s_skipped > 0U) {
      log_line("(%lu events not shown)", (unsigned long)s_skipped);
      s_skipped = 0U;
    }
    s_window_started = true;
    s_window_ms = now;
    s_window_lines = 0U;
  }
}

/** An event's line, when the rate allows (at most EVENT_BURST a window), else counted. */
static void log_event_line(const char *format, ...) {
  log_poll();
  if (s_window_lines < EVENT_BURST) {
    va_list args;

    s_window_lines++;
    va_start(args, format);
    log_vline(format, args);
    va_end(args);
  } else {
    s_skipped++;
  }
}

/** Peer text, printable: non-printable bytes as \xNN. */
static void keep_text(char *dst, size_t size, const uint8_t *text, size_t len) {
  size_t used = 0U;

  for (size_t i = 0U; i < len && used + 5U < size; i++) {
    if (text[i] >= 0x20U && text[i] < 0x7FU && text[i] != '\\') {
      dst[used++] = (char)text[i];
    } else {
      used += (size_t)snprintf(&dst[used], size - used, "\\x%02X", (unsigned)text[i]);
    }
  }
  dst[used] = '\0';
}

/** Send text to the client, each newline as CR LF; a failed send ends the session. */
static void say(const char *text) {
  if (!s_over && otelnet_write_text(&s_srv.t, (const uint8_t *)text, strlen(text)) < 0) {
    s_over = true;
  }
}

/** Ask for our ECHO on or off, when it isn't already. */
static void set_echo(otelnet_t *t, bool on) {
  if (otelnet_local_enabled(t, OTELNET_OPT_ECHO) != on) {
    (void)otelnet_request_local(t, OTELNET_OPT_ECHO, on);
  }
}

/** One event: logged, and acted on. */
static void on_event(otelnet_t *t, const otelnet_event_t *ev, void *ctx) {
  char text[TEXT_MAX];

  (void)ctx;
  switch (ev->type) {
  case OTELNET_EV_WINDOW:
    s_width = ev->window.width;
    s_height = ev->window.height;
    log_event_line("window %ux%u", (unsigned)s_width, (unsigned)s_height);
    break;
  case OTELNET_EV_TTYPE: {
    /* RFC 1091: the last name sent twice ends the list; the first one again, a new round. */
    bool more;

    keep_text(text, sizeof(text), ev->text.ptr, ev->text.len);
    more = (s_ttypes == 0U) || ((strcmp(text, s_last_ttype) != 0) && (strcmp(text, s_ttype) != 0));
    if (s_ttypes == 0U) {
      memcpy(s_ttype, text, sizeof(text));
    }
    memcpy(s_last_ttype, text, sizeof(text));
    s_ttypes++;
    log_event_line("terminal type %s", text);
    if (more && s_ttypes < TTYPES) {
      (void)otelnet_ttype_request(t);
    }
    break;
  }
  case OTELNET_EV_TSPEED:
    log_event_line("terminal speed %lu,%lu", (unsigned long)ev->tspeed.tx,
                   (unsigned long)ev->tspeed.rx);
    break;
  case OTELNET_EV_XDISPLOC:
  case OTELNET_EV_CHARSET:
    keep_text(text, sizeof(text), ev->text.ptr, ev->text.len);
    log_event_line("%s %s", (ev->type == OTELNET_EV_XDISPLOC) ? "X display" : "character set",
                   (ev->text.len > 0U) ? text : "(refused)");
    break;
  case OTELNET_EV_ENVIRON: {
    char value[TEXT_MAX];

    if (ev->env.cmd == OTELNET_SB_IS && ev->env.index == 0U) {
      s_env_count = 0U;
    }
    if (ev->env.count > 0U) {
      s_env_count++;
      keep_text(text, sizeof(text), ev->env.name.ptr, ev->env.name.len);
      keep_text(value, sizeof(value), ev->env.value.ptr, ev->env.value.len);
      log_event_line("environment %s%s%s", text, ev->env.has_value ? "=" : " (undefined)",
                     ev->env.has_value ? value : "");
    }
    break;
  }
  case OTELNET_EV_OPTION:
    log_event_line("%s (%s side) %s", otelnet_option_name(ev->option.code),
                   ev->option.local ? "our" : "the peer's",
                   ev->option.on ? "on" : (ev->option.refused ? "refused" : "off"));
    if (ev->option.code == OTELNET_OPT_NEW_ENVIRON && !ev->option.local && ev->option.refused) {
      /* An older client: the old ENVIRON (RFC 1408, with RFC 1571's rules). */
      (void)otelnet_request_remote(t, OTELNET_OPT_ENVIRON, true);
    } else if (ev->option.code == OTELNET_OPT_CHARSET && ev->option.local && ev->option.on) {
      (void)otelnet_charset_request(t);
    } else if (ev->option.code == OTELNET_OPT_LINEMODE && !ev->option.local && !ev->option.on) {
      set_echo(t, true); /* no more local editing */
    }
    break;
  case OTELNET_EV_LINEMODE:
    if (ev->linemode.what == OTELNET_LM_MODE) {
      /* With EDIT the client edits and echoes each line itself. */
      log_event_line("line mode: mode 0x%02X", (unsigned)ev->linemode.mode);
      set_echo(t, (ev->linemode.mode & OTELNET_LM_MODE_EDIT) == 0U);
    }
    break;
  case OTELNET_EV_COMMAND:
    log_event_line("command %s", otelnet_command_name(ev->command));
    if (ev->command == OTELNET_CMD_IP || ev->command == OTELNET_CMD_ABORT) {
      s_line_len = 0U;
      say("^C\n> ");
    }
    break;
  case OTELNET_EV_WARNING:
    log_event_line("warning %s%s%s", otelnet_warning_name(ev->warning.code),
                   ev->warning.has_option ? ", option " : "",
                   ev->warning.has_option ? otelnet_option_name(ev->warning.option) : "");
    break;
  default:
    break;
  }
}

/** Start the session on the client that just came. */
static bool session_start(void) {
  otelnet_t *t = &s_srv.t;
  const otelnet_mem_t mem = {s_rx, sizeof(s_rx), s_sb, sizeof(s_sb), s_slots, 16U};
  const uint8_t both = (uint8_t)(OTELNET_POLICY_LOCAL | OTELNET_POLICY_REMOTE);
  otelnet_io_t io;
  bool ok;

  s_width = 0U;
  s_height = 0U;
  s_ttypes = 0U;
  s_env_count = 0U;
  s_line_len = 0U;
  s_over = false;
  memset(&s_linemode, 0, sizeof(s_linemode));
  s_linemode.mode = (uint8_t)(OTELNET_LM_MODE_EDIT | OTELNET_LM_MODE_TRAPSIG);
  memset(&s_charset, 0, sizeof(s_charset));
  s_charset.names = s_charsets;
  s_charset.count = 2U;
  s_lflow.restart = OTELNET_LFLOW_RESTART_ANY;
  memset(&s_old_environ, 0, sizeof(s_old_environ));
  otelnet_arduino_attach(&s_conn, t, &io);
  ok = (otelnet_server_init(&s_srv, &io, &mem) == OTELNET_OK);
  otelnet_server_map_ec_el(&s_srv, 0x08U, 0x15U);
  otelnet_set_text_input(t, true); /* the client's typing as text: each Enter one LF */
  ok = ok && (otelnet_use(t, &otelnet_opt_binary, NULL, both) == OTELNET_OK) &&
       (otelnet_use(t, &otelnet_opt_ttype, NULL, OTELNET_POLICY_REMOTE) == OTELNET_OK) &&
       (otelnet_use(t, &otelnet_opt_tspeed, NULL, OTELNET_POLICY_REMOTE) == OTELNET_OK) &&
       (otelnet_use(t, &otelnet_opt_xdisploc, NULL, OTELNET_POLICY_REMOTE) == OTELNET_OK) &&
       (otelnet_use(t, &otelnet_opt_new_environ, NULL, OTELNET_POLICY_REMOTE) == OTELNET_OK) &&
       (otelnet_use(t, &otelnet_opt_environ, &s_old_environ, OTELNET_POLICY_REMOTE) == OTELNET_OK) &&
       (otelnet_use(t, &otelnet_opt_linemode, &s_linemode, OTELNET_POLICY_REMOTE) == OTELNET_OK) &&
       (otelnet_use(t, &otelnet_opt_lflow, &s_lflow, OTELNET_POLICY_REMOTE) == OTELNET_OK) &&
       (otelnet_use(t, &otelnet_opt_charset, &s_charset, both) == OTELNET_OK);
  otelnet_set_handler(t, on_event, NULL);
  ok = ok && (otelnet_server_negotiate(&s_srv) == OTELNET_OK) &&
       (otelnet_request_remote(t, OTELNET_OPT_TTYPE, true) == OTELNET_OK) &&
       (otelnet_request_remote(t, OTELNET_OPT_TSPEED, true) == OTELNET_OK) &&
       (otelnet_request_remote(t, OTELNET_OPT_XDISPLOC, true) == OTELNET_OK) &&
       (otelnet_request_remote(t, OTELNET_OPT_NEW_ENVIRON, true) == OTELNET_OK) &&
       (otelnet_request_remote(t, OTELNET_OPT_LINEMODE, true) == OTELNET_OK) &&
       (otelnet_request_remote(t, OTELNET_OPT_LFLOW, true) == OTELNET_OK) &&
       (otelnet_request_local(t, OTELNET_OPT_CHARSET, true) == OTELNET_OK);
  say("OpenTelnet example server.\nType a line: 'info' shows what your terminal told the "
      "server, 'quit' ends.\n> ");

  return ok && !s_over && (otelnet_flush(t) == OTELNET_OK);
}

/** A line is complete. */
static void session_line(void) {
  char text[96];

  s_line[s_line_len] = '\0';
  if (strcmp(s_line, "quit") == 0) {
    say("Bye.\n");
    s_over = true;
  } else if (strcmp(s_line, "info") == 0) {
    snprintf(text, sizeof(text), "Window: %ux%u\nTerminal type: %s (%u sent)\n",
             (unsigned)s_width, (unsigned)s_height, (s_ttypes > 0U) ? s_ttype : "unknown",
             (unsigned)s_ttypes);
    say(text);
    snprintf(text, sizeof(text), "Line mode: %s\nEnvironment: %u variables\n> ",
             otelnet_remote_enabled(&s_srv.t, OTELNET_OPT_LINEMODE) ? "on" : "off",
             (unsigned)s_env_count);
    say(text);
  } else if (s_line_len > 0U) {
    say("You typed: ");
    say(s_line);
    say("\n> ");
  } else {
    say("> ");
  }
  s_line_len = 0U;
}

/** One byte the client typed. */
static void session_key(uint8_t b) {
  bool echo = otelnet_local_enabled(&s_srv.t, OTELNET_OPT_ECHO);

  if (b == '\n') {
    /* An end of line (text input reads each as one LF) */
    if (echo) {
      say("\n");
    }
    session_line();
  } else if (b == 0x08U || b == 0x7FU) {
    if (s_line_len > 0U) {
      s_line_len--;
      if (echo) {
        say("\b \b");
      }
    }
  } else if (b >= 0x20U && s_line_len < INPUT_LINE_MAX) {
    s_line[s_line_len++] = (char)b;
    if (echo && otelnet_write(&s_srv.t, &b, 1U) < 0) {
      s_over = true;
    }
  }
}

void setup() {
  uint32_t start = (uint32_t)millis();

  Serial.begin(115200);
  while (!Serial && ((uint32_t)millis() - start) < USB_WAIT_MS) {
    /* Waiting for a serial monitor. */
  }
  Serial.println("Joining the WiFi network ...");
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  otelnet_arduino_init(&s_conn);
  otelnet_arduino_server_init(&s_server, &s_wifi_server);
}

void loop() {
  int32_t ev = OTELNET_ARDUINO_NONE;

  log_poll();
  if (WiFi.status() == WL_CONNECTED) {
    ev = otelnet_arduino_server_poll(&s_server, &s_conn);
  }

  if (ev == OTELNET_ARDUINO_LISTENING) {
    Serial.print("OpenTelnet example server on ");
    Serial.print(WiFi.localIP());
    log_line(", port %u", (unsigned)EXAMPLE_PORT);
  } else if (ev == OTELNET_ARDUINO_CONNECTED) {
    Serial.println("Client connected");
    s_session = session_start();
  } else if (ev == OTELNET_ARDUINO_REFUSED) {
    Serial.println("A client was turned away: a session runs");
  }
  if (s_session) {
    otelnet_t *t = &s_srv.t;
    int32_t a = otelnet_available(t);

    while (a == 1 && !s_over) {
      session_key((uint8_t)otelnet_read(t));
      a = s_over ? a : otelnet_available(t);
    }
    if (a < 0 || s_over || otelnet_flush(t) != OTELNET_OK) {
      otelnet_arduino_close(&s_conn);
      s_session = false;
      Serial.println("Client gone");
    }
  }
}
