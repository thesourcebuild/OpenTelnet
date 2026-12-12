/**
 * @file example_session.h
 * @brief The example servers' session: a line echo over one connection, with every option
 *        OpenTelnet implements.
 *
 * The session offers ECHO, SGA and NAWS (the server role), then asks for TTYPE, TSPEED,
 * XDISPLOC, NEW-ENVIRON (the old ENVIRON when NEW-ENVIRON is refused), LINEMODE, LFLOW and
 * CHARSET; a client that offers COM-PORT gets a port that remembers its settings, and BINARY
 * is accepted both ways. Each line typed is answered; @c info shows what the client's
 * terminal told the server (window, terminal type, speeds, display, character set,
 * environment), @c quit ends the session. Every event is logged on the console
 * (example_log.h).
 *
 * The server echoes what is typed (WILL ECHO), except while LINEMODE's EDIT is on: the client
 * then edits and echoes each line itself (RFC 1184), as BSD telnetd does.
 *
 * Terminal types are asked for until a name repeats (RFC 1091's end of the list, or the first
 * name again) or after @c EXAMPLE_SESSION_TTYPES names, so a client that cycles forever can't
 * keep the server asking.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef EXAMPLE_SESSION_H
#define EXAMPLE_SESSION_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "example_comport.h"
#include "example_log.h"
#include "otelnet.h"

#define EXAMPLE_SESSION_RX     256U /**< Receive buffer. */
#define EXAMPLE_SESSION_SB     256U /**< Subnegotiation buffer (an environment list, SLC). */
#define EXAMPLE_SESSION_SLOTS  16U  /**< Option table: the server's 5 and the session's 10. */
#define EXAMPLE_SESSION_TTYPES 16U  /**< The most terminal types asked for. */
#define EXAMPLE_SESSION_ENV    8U   /**< The environment variables kept. */
#define EXAMPLE_SESSION_TEXT   48U  /**< The longest text kept (terminal type, display, ...). */
#define EXAMPLE_SESSION_LINE   80U  /**< The longest line typed. */

/** @brief One environment variable the client sent (printable text). */
typedef struct {
  char name[EXAMPLE_SESSION_TEXT];  /**< Its name. */
  char value[EXAMPLE_SESSION_TEXT]; /**< Its value. */
  bool defined;                     /**< false: sent "undefined" (no VALUE). */
  bool user;                        /**< A USERVAR. */
} example_env_entry_t;

/** @brief One session: the connection, its memory, its options and what it learnt. */
typedef struct {
  otelnet_server_t srv;                       /**< The connection (core functions: &srv.t). */
  uint8_t rx[EXAMPLE_SESSION_RX];             /**< Its receive buffer. */
  uint8_t sb[EXAMPLE_SESSION_SB];             /**< Its subnegotiation buffer. */
  otelnet_slot_t slots[EXAMPLE_SESSION_SLOTS]; /**< Its option table. */
  example_log_t log;                          /**< Its event log. */
  otelnet_environ_t old_environ;              /**< The old ENVIRON's state. */
  otelnet_linemode_t linemode;                /**< LINEMODE's state. */
  otelnet_lflow_t lflow;                      /**< LFLOW's state. */
  otelnet_charset_t charset;                  /**< CHARSET's state. */
  otelnet_comport_t comport_state;            /**< COM-PORT's state. */
  example_comport_t comport;                  /**< The port COM-PORT drives. */
  uint16_t width;                             /**< Window width (0: unknown). */
  uint16_t height;                            /**< Window height. */
  char ttype[EXAMPLE_SESSION_TEXT];           /**< The first terminal type. */
  char last_ttype[EXAMPLE_SESSION_TEXT];      /**< The latest one. */
  uint8_t ttypes;                             /**< Terminal types received. */
  bool have_speed;                            /**< The speeds are known. */
  uint32_t tx;                                /**< Transmit speed. */
  uint32_t rx_speed;                          /**< Receive speed. */
  char display[EXAMPLE_SESSION_TEXT];         /**< X display. */
  char charset_name[EXAMPLE_SESSION_TEXT];    /**< The character set agreed. */
  example_env_entry_t env[EXAMPLE_SESSION_ENV]; /**< The environment. */
  size_t env_count;                           /**< Variables in it. */
  char line[EXAMPLE_SESSION_LINE + 1U];       /**< The line being typed. */
  size_t line_len;                            /**< Its length. */
  bool after_cr;                              /**< The last byte was CR (CR LF ends one line). */
  bool over;                                  /**< The client typed quit, or a send failed. */
} example_session_t;

/**
 * @brief Start a session on a new connection: the server role, every option, the offer and
 *        the requests, and the greeting.
 *
 * @param[out] s          The session (its memory included).
 * @param[in]  io         The port's I/O for the connection.
 * @param[in]  print      The console the events are logged on.
 * @param[in]  print_ctx  Its context.
 * @param[in]  now_ms     The clock.
 * @param[in]  prefix     Put before each logged line ("[2] " in a multi-session server), or
 *                        NULL.
 * @return @c OTELNET_OK, or @c OTELNET_ERR when the connection failed at once.
 */
int8_t example_session_start(example_session_t *s, const otelnet_io_t *io, example_print_fn print,
                             void *print_ctx, example_now_fn now_ms, const char *prefix);

/**
 * @brief Read what the client has sent and answer it; call it whenever input may be waiting.
 * @return @c OTELNET_OK while the session goes on; @c OTELNET_ERR when the client has gone
 *         or typed quit (then close the connection).
 */
int8_t example_session_poll(example_session_t *s);

#ifdef __cplusplus
}
#endif

#endif /* EXAMPLE_SESSION_H */
