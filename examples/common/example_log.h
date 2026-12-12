/**
 * @file example_log.h
 * @brief The examples' event log: one line per OpenTelnet event, safe to print on a console.
 *
 * Text from the peer (terminal type, environment, display, ...) is printed with every byte
 * outside printable ASCII as @c \\xNN, so a client can't send escape sequences to the
 * console through it. Warnings are printed at most once per second, with a count of those
 * skipped, so a flood of bad input can't stall the decoder on a slow console.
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

/** @brief The shortest time between two warning lines. */
#define EXAMPLE_LOG_WARNING_MS 1000U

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
  bool warned;            /**< A warning line has been printed. */
  uint32_t warning_ms;    /**< When the last one was. */
  uint32_t skipped;       /**< Warnings not printed since. */
} example_log_t;

/** @brief Prepare a log. */
void example_log_init(example_log_t *log, example_print_fn print, void *print_ctx,
                      example_now_fn now_ms, const char *prefix);

/** @brief Print a line of the example's own (printed as given). */
void example_log_line(example_log_t *log, const char *line);

/** @brief Print one event (a warning only when the rate allows). */
void example_log_event(example_log_t *log, const otelnet_event_t *ev);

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
