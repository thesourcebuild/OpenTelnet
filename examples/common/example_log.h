/**
 * @file example_log.h
 * @brief The examples' event log: one line per OpenTelnet event, safe to print on a console.
 *
 * Text from the peer (terminal type, environment, display, ...) is printed with every byte
 * outside printable ASCII as @c \\xNN, so a client can't send escape sequences to the
 * console through it. Event lines are rate-limited: at most @c EXAMPLE_LOG_BURST a second,
 * the rest counted and reported ("(12 events not shown)") once the second is over, on the
 * next event or at example_log_poll(). So no flood of input, valid or not (BRK, resizes,
 * malformed blocks), can stall the decoder on a slow console.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef EXAMPLE_LOG_H
#define EXAMPLE_LOG_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "otelnet.h"

/** @brief The longest line the log prints (longer text is cut, with "..."). */
#define EXAMPLE_LOG_LINE 160U

/** @brief The most event lines printed in one window; the rest are counted. */
#define EXAMPLE_LOG_BURST 10U

/** @brief The rate limit's window, in milliseconds. */
#define EXAMPLE_LOG_WINDOW_MS 1000U

/** @brief Print one line (no line end) on the console. */
typedef void (*example_print_fn)(void *ctx, const char *line);

/** @brief Milliseconds from any start (wraps: only differences are used). */
typedef uint32_t (*example_now_fn)(void);

/** @brief The log of one connection. */
typedef struct {
  example_print_fn print; /**< The console. */
  void *print_ctx;        /**< Its context. */
  example_now_fn now_ms;  /**< The clock, for the warnings' rate. */
  const char *prefix;     /**< Put before each line ("[2] ", ...), or NULL. */
  bool started;           /**< A window has begun. */
  uint32_t window_ms;     /**< When the current window began. */
  uint32_t lines;         /**< Event lines printed in it. */
  uint32_t skipped;       /**< Event lines not printed, still to report. */
} example_log_t;

/** @brief Prepare a log. */
void example_log_init(example_log_t *log, example_print_fn print, void *print_ctx,
                      example_now_fn now_ms, const char *prefix);

/** @brief Print a line of the example's own (printed as given). */
void example_log_line(example_log_t *log, const char *line);

/** @brief Print one event, when the rate allows (else count it). */
void example_log_event(example_log_t *log, const otelnet_event_t *ev);

/** @brief Report the events not shown once their window is over; call it from time to time
 *         (the examples' poll functions do), so a count isn't lost when a flood stops. */
void example_log_poll(example_log_t *log);

/**
 * @brief Append @p len bytes of peer text to @p out (NUL-terminated, @p size bytes in all),
 *        printable ASCII as it is and every other byte as @c \\xNN; cut with "..." when it
 *        doesn't fit.
 * @return The length of @p out now.
 */
size_t example_text(char *out, size_t size, const uint8_t *text, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* EXAMPLE_LOG_H */
