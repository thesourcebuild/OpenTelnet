/**
 * @file otelnet_trace.h
 * @brief A Telnet stream in words, for otelnet_proxy: what one side sends, decoded into
 *        lines (data, commands, negotiations, subnegotiations) without taking part in the
 *        protocol. One trace per direction.
 *
 * Each line starts with the sending side's name: @c client: "ls\r\n", @c server: DO NAWS,
 * @c client: SB NAWS 80x24. Data comes out as a C string literal, cut after each LF and at the
 * end of each feed, so typing shows as it happens. A subnegotiation shows its option and
 * payload, with the IS / SEND / INFO byte named for the options that use it, NAWS as its
 * window size, and other bytes as text where printable and hex elsewhere.
 *
 * Elements cut across feeds (a command, a negotiation, a subnegotiation) are put together
 * first: the state is kept between feeds.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef OTELNET_TRACE_H
#define OTELNET_TRACE_H

/* C++ detection */
#ifdef __cplusplus
extern "C" {
#endif

/*=======================================================================================
 * Includes
 *=======================================================================================*/

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*=======================================================================================
 * Public Defines
 *=======================================================================================*/

/** @brief The longest line given to the output, its terminating NUL included. */
#define OTELNET_TRACE_LINE_MAX 200U

/** @brief The most subnegotiation bytes kept (option byte included); the rest is counted. */
#define OTELNET_TRACE_SB_MAX 64U

/*=======================================================================================
 * Public Types
 *=======================================================================================*/

/** @brief Where the lines go: one complete line, without a newline, valid during the call. */
typedef void (*otelnet_trace_out_fn)(void *ctx, const char *line);

/** @brief One direction's trace. Fields are internal. */
typedef struct {
  const char *who;                   /**< The sending side's name, before each line. */
  otelnet_trace_out_fn out;          /**< Where the lines go. */
  void *ctx;                         /**< Its context. */
  uint8_t state;                     /**< Parser state. */
  uint8_t verb;                      /**< WILL / WONT / DO / DONT awaiting its option. */
  uint8_t sb[OTELNET_TRACE_SB_MAX];  /**< The subnegotiation: option byte, then payload. */
  size_t sb_len;                     /**< Bytes kept in @c sb. */
  size_t sb_count;                   /**< Bytes in the subnegotiation, kept or not. */
  char line[OTELNET_TRACE_LINE_MAX]; /**< The line being built. */
  size_t line_len;                   /**< Its length. */
  bool in_data;                      /**< The line being built is data (a string open). */
} otelnet_trace_t;

/*=======================================================================================
 * Public Function Prototypes
 *=======================================================================================*/

/**
 * @brief Start a trace of what @p who sends.
 *
 * @param[out] tr   The trace.
 * @param[in]  who  The sending side's name (kept by pointer), such as "client".
 * @param[in]  out  Where the lines go.
 * @param[in]  ctx  Passed back to @p out.
 */
void otelnet_trace_init(otelnet_trace_t *tr, const char *who, otelnet_trace_out_fn out,
                        void *ctx);

/**
 * @brief Decode @p len bytes the side sent: a line for each element they complete, and the
 *        data among them, up to the end of @p buf.
 */
void otelnet_trace_feed(otelnet_trace_t *tr, const uint8_t *buf, size_t len);

/**
 * @brief The side's connection has ended: a line for an element it left unfinished (a
 *        command, a negotiation or a subnegotiation), and a fresh start.
 */
void otelnet_trace_end(otelnet_trace_t *tr);

/**
 * @brief An option's short name, as RFCs and @c arpa/telnet.h spell it ("NAWS", "TTYPE"), the
 *        MUD protocols' too ("MSSP", "ZMP", "GMCP"), or NULL for an option without one.
 */
const char *otelnet_trace_option_name(uint8_t opt);

#ifdef __cplusplus
}
#endif

#endif /* OTELNET_TRACE_H */

/*################################### END OF FILE ######################################*/
