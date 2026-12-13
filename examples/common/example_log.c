/**
 * @file example_log.c
 * @brief The examples' event log (see example_log.h).
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "example_log.h"

/** @brief RFC 2217's command names, by the client's code (0..12). */
static const char *const s_comport_names[] = {
    "SIGNATURE",          "SET-BAUDRATE",        "SET-DATASIZE",       "SET-PARITY",
    "SET-STOPSIZE",       "SET-CONTROL",         "NOTIFY-LINESTATE",   "NOTIFY-MODEMSTATE",
    "FLOWCONTROL-SUSPEND", "FLOWCONTROL-RESUME", "SET-LINESTATE-MASK", "SET-MODEMSTATE-MASK",
    "PURGE-DATA",
};

/** @brief RFC 1372's modes, by code (0..3). */
static const char *const s_lflow_names[] = {"OFF", "ON", "RESTART-ANY", "RESTART-XON"};

static size_t log_put(char *out, size_t size, size_t used, const char *s);
static void log_describe(const otelnet_event_t *ev, char *line, size_t size);
static void log_print(example_log_t *log, const char *line);
static void log_window(example_log_t *log);

void example_log_init(example_log_t *log, example_print_fn print, void *print_ctx,
                      example_now_fn now_ms, const char *prefix) {
  if (log != NULL) {
    log->print = print;
    log->print_ctx = print_ctx;
    log->now_ms = now_ms;
    log->prefix = prefix;
    log->started = false;
    log->window_ms = 0U;
    log->lines = 0U;
    log->skipped = 0U;
  }
}

void example_log_line(example_log_t *log, const char *line) {
  if (log != NULL && line != NULL) {
    log_print(log, line);
  }
}

void example_log_event(example_log_t *log, const otelnet_event_t *ev) {
  char line[EXAMPLE_LOG_LINE];

  if (log != NULL && ev != NULL) {
    log_window(log);
    if (log->lines < EXAMPLE_LOG_BURST) {
      log->lines++;
      log_describe(ev, line, sizeof(line));
      log_print(log, line);
    } else {
      log->skipped++;
    }
  }
}

void example_log_poll(example_log_t *log) {
  if (log != NULL) {
    log_window(log);
  }
}

size_t example_text(char *out, size_t size, const uint8_t *text, size_t len) {
  size_t used = strlen(out);
  bool cut = false;

  for (size_t i = 0U; i < len && !cut; i++) {
    char one[5];

    if (text[i] >= 0x20U && text[i] < 0x7FU && text[i] != (uint8_t)'\\') {
      one[0] = (char)text[i];
      one[1] = '\0';
    } else {
      (void)snprintf(one, sizeof(one), "\\x%02X", (unsigned)text[i]);
    }
    /* Room for this, and for "..." should more follow. */
    cut = (used + strlen(one) + 4U > size);
    if (!cut) {
      used = log_put(out, size, used, one);
    }
  }
  if (cut) {
    used = log_put(out, size, used, "...");
  }

  return used;
}

/** @brief Append @p s to @p out (cut at its end), and return the length of @p out now. */
static size_t log_put(char *out, size_t size, size_t used, const char *s) {
  size_t n = strlen(s);
  size_t room = (size > used + 1U) ? (size - used - 1U) : 0U;
  size_t take = (n < room) ? n : room;

  (void)memcpy(&out[used], s, take);
  out[used + take] = '\0';

  return used + take;
}

/** @brief One event, as a line. */
static void log_describe(const otelnet_event_t *ev, char *line, size_t size) {
  line[0] = '\0';
  switch (ev->type) {
  case OTELNET_EV_WINDOW:
    (void)snprintf(line, size, "window %ux%u", (unsigned)ev->window.width,
                   (unsigned)ev->window.height);
    break;
  case OTELNET_EV_TTYPE:
    (void)log_put(line, size, 0U, "terminal type ");
    (void)example_text(line, size, ev->text.ptr, ev->text.len);
    break;
  case OTELNET_EV_XDISPLOC:
    (void)log_put(line, size, 0U, "X display ");
    (void)example_text(line, size, ev->text.ptr, ev->text.len);
    break;
  case OTELNET_EV_CHARSET:
    if (ev->text.len == 0U) {
      (void)log_put(line, size, 0U, "character set: our request was refused");
    } else {
      (void)log_put(line, size, 0U, "character set ");
      (void)example_text(line, size, ev->text.ptr, ev->text.len);
    }
    break;
  case OTELNET_EV_TSPEED:
    (void)snprintf(line, size, "terminal speed %lu,%lu", (unsigned long)ev->tspeed.tx,
                   (unsigned long)ev->tspeed.rx);
    break;
  case OTELNET_EV_ENVIRON:
    (void)snprintf(line, size, "%s %s ", otelnet_option_name(ev->env.option),
                   (ev->env.cmd == OTELNET_SB_INFO) ? "INFO" : "IS");
    if (ev->env.count == 0U) {
      (void)log_put(line, size, strlen(line), "(no variables)");
    } else {
      (void)log_put(line, size, strlen(line),
                    (ev->env.kind == OTELNET_ENV_USERVAR) ? "USERVAR " : "VAR ");
      (void)example_text(line, size, ev->env.name.ptr, ev->env.name.len);
      if (ev->env.has_value) {
        (void)log_put(line, size, strlen(line), "=");
        (void)example_text(line, size, ev->env.value.ptr, ev->env.value.len);
      } else {
        (void)log_put(line, size, strlen(line), " (undefined)");
      }
    }
    break;
  case OTELNET_EV_COMMAND:
    (void)snprintf(line, size, "command %s", otelnet_command_name(ev->command));
    break;
  case OTELNET_EV_OPTION:
    (void)snprintf(line, size, "%s (%s side) %s", otelnet_option_name(ev->option.code),
                   ev->option.local ? "our" : "the peer's",
                   ev->option.on ? "on" : (ev->option.refused ? "refused" : "off"));
    break;
  case OTELNET_EV_COMPORT:
    if (ev->comport.command == OTELNET_CPC_SIGNATURE) {
      (void)log_put(line, size, 0U, "COM-PORT signature ");
      (void)example_text(line, size, ev->comport.text.ptr, ev->comport.text.len);
    } else {
      (void)snprintf(line, size, "COM-PORT %s %lu%s",
                     (ev->comport.command < (sizeof(s_comport_names) / sizeof(s_comport_names[0])))
                         ? s_comport_names[ev->comport.command]
                         : "?",
                     (unsigned long)ev->comport.value, ev->comport.query ? " (query)" : "");
    }
    break;
  case OTELNET_EV_LINEMODE:
    if (ev->linemode.what == OTELNET_LM_MODE) {
      (void)snprintf(line, size, "line mode: MODE%s%s%s%s",
                     ((ev->linemode.mode & OTELNET_LM_MODE_EDIT) != 0U) ? " EDIT" : "",
                     ((ev->linemode.mode & OTELNET_LM_MODE_TRAPSIG) != 0U) ? " TRAPSIG" : "",
                     ((ev->linemode.mode & OTELNET_LM_MODE_SOFT_TAB) != 0U) ? " SOFT_TAB" : "",
                     ((ev->linemode.mode & OTELNET_LM_MODE_LIT_ECHO) != 0U) ? " LIT_ECHO" : "");
    } else if (ev->linemode.what == OTELNET_LM_SLC) {
      (void)snprintf(line, size, "line mode: %s = 0x%02X (level %u)",
                     otelnet_slc_name(ev->linemode.function), (unsigned)ev->linemode.value,
                     (unsigned)(ev->linemode.flags & OTELNET_SLC_LEVELBITS));
    } else {
      (void)snprintf(line, size, "line mode: forward mask %s", ev->linemode.forward ? "on" : "off");
    }
    break;
  case OTELNET_EV_LFLOW:
    (void)snprintf(line, size, "flow control %s",
                   (ev->lflow.mode < 4U) ? s_lflow_names[ev->lflow.mode] : "?");
    break;
  case OTELNET_EV_EOR:
    (void)log_put(line, size, 0U, "end of record");
    break;
  case OTELNET_EV_TIMING_MARK:
    (void)snprintf(line, size, "timing mark answered %s", ev->timing_mark.will ? "WILL" : "WONT");
    break;
  case OTELNET_EV_STATUS:
    if (ev->status.count == 0U) {
      (void)log_put(line, size, 0U, "status: nothing on");
    } else {
      (void)snprintf(line, size, "status %u/%u: %s %s", (unsigned)(ev->status.index + 1U),
                     (unsigned)ev->status.count, otelnet_command_name(ev->status.verb),
                     otelnet_option_name(ev->status.option));
    }
    break;
  case OTELNET_EV_SB:
    (void)snprintf(line, size, "subnegotiation of option %u, %lu bytes", (unsigned)ev->sb.option,
                   (unsigned long)ev->sb.data.len);
    break;
  case OTELNET_EV_WARNING:
    (void)snprintf(line, size, "warning %s%s%s", otelnet_warning_name(ev->warning.code),
                   ev->warning.has_option ? ", option " : "",
                   ev->warning.has_option ? otelnet_option_name(ev->warning.option) : "");
    break;
  default:
    (void)snprintf(line, size, "event %u", (unsigned)ev->type);
    break;
  }
}

/** @brief A new window once the last is over: report what it didn't show, and count afresh. */
static void log_window(example_log_t *log) {
  uint32_t now = log->now_ms();

  if (!log->started || (uint32_t)(now - log->window_ms) >= EXAMPLE_LOG_WINDOW_MS) {
    if (log->skipped > 0U) {
      char line[40];

      (void)snprintf(line, sizeof(line), "(%lu events not shown)", (unsigned long)log->skipped);
      log_print(log, line);
      log->skipped = 0U;
    }
    log->started = true;
    log->window_ms = now;
    log->lines = 0U;
  }
}

/** @brief Print a line, after the log's prefix. */
static void log_print(example_log_t *log, const char *line) {
  char out[EXAMPLE_LOG_LINE + 16U];

  out[0] = '\0';
  if (log->prefix != NULL) {
    (void)log_put(out, sizeof(out), 0U, log->prefix);
  }
  (void)log_put(out, sizeof(out), strlen(out), line);
  log->print(log->print_ctx, out);
}
