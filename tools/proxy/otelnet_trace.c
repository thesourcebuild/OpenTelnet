/**
 * @file otelnet_trace.c
 * @brief A Telnet stream in words (see otelnet_trace.h).
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

/*=======================================================================================
 * Includes
 *=======================================================================================*/

#include <stdio.h>
#include <string.h>

#include "otelnet_opcodes.h"
#include "otelnet_trace.h"

/*=======================================================================================
 * Private Defines
 *=======================================================================================*/

#define TRACE_ST_DATA   0U /**< Data, or the start of a command. */
#define TRACE_ST_IAC    1U /**< IAC: the command byte comes next. */
#define TRACE_ST_VERB   2U /**< WILL / WONT / DO / DONT: the option comes next. */
#define TRACE_ST_SB     3U /**< Inside a subnegotiation. */
#define TRACE_ST_SB_IAC 4U /**< IAC inside a subnegotiation. */

/** @brief What a cut line ends with. */
#define TRACE_CUT "..."

/** @brief Room kept at the end of a line: the closing quote of a string, or TRACE_CUT, and
 *         the NUL. */
#define TRACE_RESERVE 5U

/** @brief The longest escape of one data byte ("\xFF"). */
#define TRACE_ESCAPE_MAX 4U

/** @brief The first command code (EOF, 236): below it, IAC and the byte are unassigned. */
#define TRACE_FIRST_COMMAND OTELNET_CMD_EOF

/*=======================================================================================
 * Private Variables
 *=======================================================================================*/

/** @brief Short option names, 0..49 (RFCs, arpa/telnet.h). */
static const char *const s_option_names[] = {
    "BINARY",       "ECHO",     "RCP",      "SGA",        "NAMS",     "STATUS",  "TM",
    "RCTE",         "NAOL",     "NAOP",     "NAOCRD",     "NAOHTS",   "NAOHTD",  "NAOFFD",
    "NAOVTS",       "NAOVTD",   "NAOLFD",   "XASCII",     "LOGOUT",   "BM",      "DET",
    "SUPDUP",       "SUPDUPOUTPUT", "SNDLOC", "TTYPE",    "EOR",      "TUID",    "OUTMRK",
    "TTYLOC",       "3270REGIME", "X3PAD",  "NAWS",       "TSPEED",   "LFLOW",   "LINEMODE",
    "XDISPLOC",     "ENVIRON",  "AUTHENTICATION", "ENCRYPT", "NEW-ENVIRON", "TN3270E",
    "XAUTH",        "CHARSET",  "RSP",      "COM-PORT",   "SLE",      "START-TLS", "KERMIT",
    "SEND-URL",     "FORWARD-X",
};

/*=======================================================================================
 * Private Function Prototypes
 *=======================================================================================*/

static void trace_byte(otelnet_trace_t *tr, uint8_t byte);
static void trace_command(otelnet_trace_t *tr, uint8_t cmd);
static void trace_data(otelnet_trace_t *tr, uint8_t byte);
static void trace_data_close(otelnet_trace_t *tr);
static void trace_sb_byte(otelnet_trace_t *tr, uint8_t byte);
static void trace_sb_line(otelnet_trace_t *tr, const char *note);
static void trace_payload(otelnet_trace_t *tr, const uint8_t *p, size_t n);
static void trace_put_text(otelnet_trace_t *tr, uint8_t byte);
static bool trace_is_text(uint8_t byte);
static void trace_begin(otelnet_trace_t *tr);
static void trace_put(otelnet_trace_t *tr, const char *s);
static void trace_put_number(otelnet_trace_t *tr, const char *format, unsigned value);
static void trace_put_option(otelnet_trace_t *tr, uint8_t opt);
static void trace_emit(otelnet_trace_t *tr);

/*=======================================================================================
 * Public Functions
 *=======================================================================================*/

void otelnet_trace_init(otelnet_trace_t *tr, const char *who, otelnet_trace_out_fn out,
                        void *ctx) {
  if (tr != NULL) {
    (void)memset(tr, 0, sizeof(*tr));
    tr->who = (who != NULL) ? who : "";
    tr->out = out;
    tr->ctx = ctx;
    tr->state = TRACE_ST_DATA;
  }
}

void otelnet_trace_feed(otelnet_trace_t *tr, const uint8_t *buf, size_t len) {
  if (tr != NULL && buf != NULL) {
    for (size_t i = 0U; i < len; i++) {
      trace_byte(tr, buf[i]);
    }
    /* What was typed shows now, not with the next line. */
    trace_data_close(tr);
  }
}

void otelnet_trace_end(otelnet_trace_t *tr) {
  if (tr != NULL) {
    trace_data_close(tr);
    if (tr->state == TRACE_ST_IAC) {
      trace_begin(tr);
      trace_put(tr, "IAC (ended before its command)");
      trace_emit(tr);
    } else if (tr->state == TRACE_ST_VERB) {
      trace_begin(tr);
      trace_put(tr, otelnet_command_name(tr->verb));
      trace_put(tr, " (ended before its option)");
      trace_emit(tr);
    } else if (tr->state == TRACE_ST_SB || tr->state == TRACE_ST_SB_IAC) {
      trace_sb_line(tr, " (ended before IAC SE)");
    } else {
      /* Nothing unfinished. */
    }
    tr->state = TRACE_ST_DATA;
    tr->sb_len = 0U;
    tr->sb_count = 0U;
  }
}

const char *otelnet_trace_option_name(uint8_t opt) {
  const char *name = NULL;

  if ((size_t)opt < (sizeof(s_option_names) / sizeof(s_option_names[0]))) {
    name = s_option_names[opt];
  } else if (opt == OTELNET_OPT_MSSP) {
    name = "MSSP";
  } else if (opt == OTELNET_OPT_ZMP) {
    name = "ZMP";
  } else if (opt == OTELNET_OPT_GMCP) {
    name = "GMCP";
  } else if (opt == 255U) {
    name = "EXOPL";
  } else {
    /* No short name. */
  }

  return name;
}

/*=======================================================================================
 * Private Functions
 *=======================================================================================*/

/* The parser ---------------------------------------------------------------------------*/

/** @brief One byte the side sent. */
static void trace_byte(otelnet_trace_t *tr, uint8_t byte) {
  switch (tr->state) {
  case TRACE_ST_DATA:
    if (byte == OTELNET_CMD_IAC) {
      tr->state = TRACE_ST_IAC;
    } else {
      trace_data(tr, byte);
    }
    break;

  case TRACE_ST_IAC:
    trace_command(tr, byte);
    break;

  case TRACE_ST_VERB:
    tr->state = TRACE_ST_DATA;
    trace_begin(tr);
    trace_put(tr, otelnet_command_name(tr->verb));
    trace_put(tr, " ");
    trace_put_option(tr, byte);
    trace_emit(tr);
    break;

  case TRACE_ST_SB:
    if (byte == OTELNET_CMD_IAC) {
      tr->state = TRACE_ST_SB_IAC;
    } else {
      trace_sb_byte(tr, byte);
    }
    break;

  case TRACE_ST_SB_IAC:
    if (byte == OTELNET_CMD_SE) {
      tr->state = TRACE_ST_DATA;
      trace_sb_line(tr, "");
    } else if (byte == OTELNET_CMD_IAC) {
      tr->state = TRACE_ST_SB;
      trace_sb_byte(tr, OTELNET_CMD_IAC);
    } else {
      /* IAC and a command inside SB: the block never ended. It is shown as it is, and the
       * command after it as any command. */
      trace_sb_line(tr, " (no IAC SE)");
      trace_command(tr, byte);
    }
    break;

  default:
    tr->state = TRACE_ST_DATA;
    break;
  }
}

/** @brief The byte after IAC. */
static void trace_command(otelnet_trace_t *tr, uint8_t cmd) {
  tr->state = TRACE_ST_DATA;
  if (cmd == OTELNET_CMD_IAC) {
    trace_data(tr, OTELNET_CMD_IAC); /* an escaped 0xFF is data */
  } else if (cmd == OTELNET_CMD_WILL || cmd == OTELNET_CMD_WONT || cmd == OTELNET_CMD_DO ||
             cmd == OTELNET_CMD_DONT) {
    trace_data_close(tr);
    tr->verb = cmd;
    tr->state = TRACE_ST_VERB;
  } else if (cmd == OTELNET_CMD_SB) {
    trace_data_close(tr);
    tr->sb_len = 0U;
    tr->sb_count = 0U;
    tr->state = TRACE_ST_SB;
  } else {
    trace_data_close(tr);
    trace_begin(tr);
    if (cmd < TRACE_FIRST_COMMAND) {
      trace_put_number(tr, "IAC %u (unassigned)", (unsigned)cmd);
    } else {
      trace_put(tr, otelnet_command_name(cmd));
    }
    trace_emit(tr);
  }
}

/* Data ---------------------------------------------------------------------------------*/

/** @brief One data byte into the data line: a C string literal, cut after a LF. */
static void trace_data(otelnet_trace_t *tr, uint8_t byte) {
  char escaped[TRACE_ESCAPE_MAX + 1U];

  if (!tr->in_data) {
    trace_begin(tr);
    trace_put(tr, "\"");
    tr->in_data = true;
  }
  if (byte == OTELNET_NVT_CR) {
    trace_put(tr, "\\r");
  } else if (byte == OTELNET_NVT_LF) {
    trace_put(tr, "\\n");
  } else if (byte == OTELNET_NVT_HT) {
    trace_put(tr, "\\t");
  } else if (trace_is_text(byte)) {
    trace_put_text(tr, byte);
  } else {
    (void)snprintf(escaped, sizeof(escaped), "\\x%02X", (unsigned)byte);
    trace_put(tr, escaped);
  }
  /* A line per line of text, and no line longer than the buffer. */
  if (byte == OTELNET_NVT_LF ||
      tr->line_len + TRACE_ESCAPE_MAX + TRACE_RESERVE >= OTELNET_TRACE_LINE_MAX) {
    trace_data_close(tr);
  }
}

/** @brief End the data line, if one is open. */
static void trace_data_close(otelnet_trace_t *tr) {
  if (tr->in_data) {
    tr->in_data = false;
    trace_put(tr, "\"");
    trace_emit(tr);
  }
}

/* Subnegotiations ----------------------------------------------------------------------*/

/** @brief One byte of a subnegotiation (the option byte first): kept while there is room,
 *         counted always. */
static void trace_sb_byte(otelnet_trace_t *tr, uint8_t byte) {
  if (tr->sb_len < OTELNET_TRACE_SB_MAX) {
    tr->sb[tr->sb_len] = byte;
    tr->sb_len++;
  }
  tr->sb_count++;
}

/** @brief The subnegotiation's line, with @p note at its end. */
static void trace_sb_line(otelnet_trace_t *tr, const char *note) {
  trace_begin(tr);
  trace_put(tr, "SB");
  if (tr->sb_len == 0U) {
    trace_put(tr, " (no option)");
  } else {
    uint8_t opt = tr->sb[0];
    const uint8_t *p = &tr->sb[1];
    size_t n = tr->sb_len - 1U;
    bool is_send = (opt == OTELNET_OPT_STATUS) || (opt == OTELNET_OPT_TTYPE) ||
                   (opt == OTELNET_OPT_TSPEED) || (opt == OTELNET_OPT_XDISPLOC) ||
                   (opt == OTELNET_OPT_ENVIRON) || (opt == OTELNET_OPT_NEW_ENVIRON);
    bool has_info = (opt == OTELNET_OPT_ENVIRON) || (opt == OTELNET_OPT_NEW_ENVIRON);

    trace_put(tr, " ");
    trace_put_option(tr, opt);
    if (opt == OTELNET_OPT_NAWS && tr->sb_count == 5U) {
      /* RFC 1073: width and height, 16 bits each */
      trace_put_number(tr, " %u", ((unsigned)p[0] << 8) | (unsigned)p[1]);
      trace_put_number(tr, "x%u", ((unsigned)p[2] << 8) | (unsigned)p[3]);
    } else {
      if (is_send && n > 0U &&
          (p[0] == OTELNET_SB_IS || p[0] == OTELNET_SB_SEND ||
           (has_info && p[0] == OTELNET_SB_INFO))) {
        static const char *const verbs[] = {" IS", " SEND", " INFO"};

        trace_put(tr, verbs[p[0]]);
        p = &p[1];
        n--;
      }
      trace_payload(tr, p, n);
      if (tr->sb_count > tr->sb_len) {
        trace_put_number(tr, " ... (%u bytes)", (unsigned)(tr->sb_count - 1U));
      }
    }
  }
  trace_put(tr, note);
  trace_emit(tr);
  tr->sb_len = 0U;
  tr->sb_count = 0U;
}

/** @brief Payload bytes: printable runs as quoted text, other bytes in hex. */
static void trace_payload(otelnet_trace_t *tr, const uint8_t *p, size_t n) {
  bool in_text = false;

  for (size_t i = 0U; i < n; i++) {
    if (trace_is_text(p[i])) {
      if (!in_text) {
        trace_put(tr, " \"");
        in_text = true;
      }
      trace_put_text(tr, p[i]);
    } else {
      if (in_text) {
        trace_put(tr, "\"");
        in_text = false;
      }
      trace_put_number(tr, " %02X", (unsigned)p[i]);
    }
  }
  if (in_text) {
    trace_put(tr, "\"");
  }
}

/** @brief A printable byte, inside quotes: '"' and '\\' escaped. */
static void trace_put_text(otelnet_trace_t *tr, uint8_t byte) {
  char text[3];

  text[0] = '\\';
  text[1] = (char)byte;
  text[2] = '\0';
  trace_put(tr, (byte == (uint8_t)'"' || byte == (uint8_t)'\\') ? text : &text[1]);
}

/** @brief A byte shown as itself: printable ASCII. */
static bool trace_is_text(uint8_t byte) {
  return byte >= 0x20U && byte < 0x7FU;
}

/* Lines --------------------------------------------------------------------------------*/

/** @brief Start a line with the side's name. */
static void trace_begin(otelnet_trace_t *tr) {
  tr->line_len = 0U;
  tr->line[0] = '\0';
  trace_put(tr, tr->who);
  trace_put(tr, ": ");
}

/** @brief Add @p s to the line; past the room left it is cut, and the line ends in
 *         TRACE_CUT. */
static void trace_put(otelnet_trace_t *tr, const char *s) {
  size_t limit = OTELNET_TRACE_LINE_MAX - TRACE_RESERVE;
  size_t i = 0U;

  while (s[i] != '\0' && tr->line_len < limit) {
    tr->line[tr->line_len] = s[i];
    tr->line_len++;
    i++;
  }
  if (s[i] != '\0' && tr->line_len == limit) {
    (void)memcpy(&tr->line[tr->line_len], TRACE_CUT, sizeof(TRACE_CUT) - 1U);
    tr->line_len += sizeof(TRACE_CUT) - 1U; /* past the limit: nothing more goes in */
  }
  tr->line[tr->line_len] = '\0';
}

/** @brief Add a number, formatted by @p format (one %u). */
static void trace_put_number(otelnet_trace_t *tr, const char *format, unsigned value) {
  char text[32];

  (void)snprintf(text, sizeof(text), format, value);
  trace_put(tr, text);
}

/** @brief Add an option: its short name, or its number. */
static void trace_put_option(otelnet_trace_t *tr, uint8_t opt) {
  const char *name = otelnet_trace_option_name(opt);

  if (name != NULL) {
    trace_put(tr, name);
  } else {
    trace_put_number(tr, "%u", (unsigned)opt);
  }
}

/** @brief Give the line to the output. */
static void trace_emit(otelnet_trace_t *tr) {
  tr->line[tr->line_len] = '\0';
  if (tr->out != NULL) {
    tr->out(tr->ctx, tr->line);
  }
  tr->line_len = 0U;
  tr->line[0] = '\0';
}

/*################################### END OF FILE ######################################*/
