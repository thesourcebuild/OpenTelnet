/**
 * @file example_client.h
 * @brief The example clients' session: a terminal on a console, over one connection.
 *
 * What the server sends goes to the console; what is typed goes to the server, a key at a
 * time, or a line at a time while the client is in line mode (the server's SGA off, or
 * LINEMODE with EDIT): the line is then edited here, with backspace and Ctrl-U, and echoed
 * here while the server doesn't echo. The client offers its window size (NAWS), terminal
 * type (TTYPE), speed (TSPEED), environment (NEW-ENVIRON), LINEMODE, LFLOW, CHARSET and
 * BINARY, and COM-PORT when asked to.
 *
 * Ctrl-] opens a command prompt (@c telnet>): @c ayt, @c ip, @c brk, @c ao, @c eof, @c susp,
 * @c abort, @c nop, @c tm (TIMING-MARK), @c status, the COM-PORT settings (@c baud,
 * @c data, @c parity, @c stop, @c dtr, @c rts, @c break, @c purge, @c signature), @c quit,
 * @c help; an empty line goes back to the session.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef EXAMPLE_CLIENT_H
#define EXAMPLE_CLIENT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "example_log.h"
#include "otelnet.h"

#define EXAMPLE_CLIENT_RX      256U  /**< Receive buffer. */
#define EXAMPLE_CLIENT_SB      256U  /**< Subnegotiation buffer. */
#define EXAMPLE_CLIENT_SLOTS   16U   /**< Option table: the client's 4 and up to 9 more. */
#define EXAMPLE_CLIENT_LINE    128U  /**< The longest line edited here. */
#define EXAMPLE_CLIENT_COMMAND 48U   /**< The longest command typed at telnet>. */
#define EXAMPLE_CLIENT_ESCAPE  0x1DU /**< Ctrl-]: the command prompt. */

/** @brief The console the client runs on. */
typedef struct {
  /** A key typed, or -1 when none is waiting (it never waits). */
  int32_t (*read_key)(void *ctx);
  /** Show bytes on the console. */
  void (*write)(void *ctx, const uint8_t *buf, size_t len);
  void *ctx; /**< The console's context. */
} example_console_t;

/** @brief What the client tells the server about itself. */
typedef struct {
  const char *term;   /**< Terminal type (TTYPE), such as "XTERM"; NULL: "UNKNOWN". */
  const char *user;   /**< USER (NEW-ENVIRON), or NULL. */
  uint16_t width;     /**< Window width (NAWS); 0: NAWS isn't offered. */
  uint16_t height;    /**< Window height. */
  uint32_t speed;     /**< Line speed (TSPEED), bits per second; 0: TSPEED isn't offered. */
  bool comport;       /**< Offer COM-PORT (to an RFC 2217 access server). */
  bool verbose;       /**< Show every event; otherwise only the answers to commands. */
  /** Take a subnegotiation for an option offered but not yet agreed
   *  (otelnet_set_sb_while_asked()), for servers that send SEND without answering our WILL,
   *  such as telnetlib3's. */
  bool sb_while_asked;
} example_client_config_t;

/** @brief One client session: the connection, its memory, its options. */
typedef struct {
  otelnet_client_t cli;                          /**< The connection (core: &cli.t). */
  uint8_t rx[EXAMPLE_CLIENT_RX];                 /**< Its receive buffer. */
  uint8_t sb[EXAMPLE_CLIENT_SB];                 /**< Its subnegotiation buffer. */
  otelnet_slot_t slots[EXAMPLE_CLIENT_SLOTS];    /**< Its option table. */
  example_console_t console;                     /**< The console. */
  example_log_t log;                             /**< Event lines, on the console. */
  bool verbose;                                  /**< Show every event. */
  otelnet_naws_t naws;                           /**< NAWS's state. */
  const char *ttype_names[1];                    /**< Our terminal type. */
  otelnet_ttype_t ttype;                         /**< TTYPE's state. */
  otelnet_tspeed_t tspeed;                       /**< TSPEED's state. */
  otelnet_env_var_t env_vars[1];                 /**< Our environment (USER). */
  otelnet_environ_t env_state;                   /**< NEW-ENVIRON's state. */
  otelnet_linemode_t linemode;                   /**< LINEMODE's state. */
  otelnet_lflow_t lflow;                         /**< LFLOW's state. */
  otelnet_charset_t charset;                     /**< CHARSET's state. */
  uint8_t line[EXAMPLE_CLIENT_LINE];             /**< The line edited here. */
  size_t line_len;                               /**< Its length. */
  bool after_cr;                                 /**< The last key was CR (CR LF is one Enter). */
  bool commanding;                               /**< At the telnet> prompt. */
  char command[EXAMPLE_CLIENT_COMMAND + 1U];     /**< The command typed. */
  size_t command_len;                            /**< Its length. */
  bool over;                                     /**< quit typed, or the server has gone. */
} example_client_t;

/**
 * @brief Start a session on a new connection: the client role, the options @p config asks
 *        for, and the offer.
 * @return @c OTELNET_OK, or @c OTELNET_ERR when the connection failed at once.
 */
int8_t example_client_start(example_client_t *c, const otelnet_io_t *io,
                            const example_console_t *console,
                            const example_client_config_t *config, example_now_fn now_ms);

/** @brief The console's window changed: tell the server (NAWS). */
void example_client_set_window(example_client_t *c, uint16_t width, uint16_t height);

/**
 * @brief Show what the server sent, and send what was typed; call it often.
 * @return @c OTELNET_OK while the session goes on; @c OTELNET_ERR when the server has gone
 *         or quit was typed (then close the connection).
 */
int8_t example_client_poll(example_client_t *c);

#ifdef __cplusplus
}
#endif

#endif /* EXAMPLE_CLIENT_H */
