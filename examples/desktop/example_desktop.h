/**
 * @file example_desktop.h
 * @brief What the desktop examples share: the clock, the console log line, and the port
 *        argument.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef EXAMPLE_DESKTOP_H
#define EXAMPLE_DESKTOP_H

#include <stdbool.h>
#include <stdint.h>

/** @brief The TCP port the examples use unless told otherwise (23 needs privileges). */
#define EXAMPLE_DEFAULT_PORT 2323U

/** @brief Milliseconds from any start (example_now_fn). */
uint32_t example_desktop_now_ms(void);

/** @brief Print one line on standard output, at once (example_print_fn). */
void example_desktop_print(void *ctx, const char *line);

/**
 * @brief A TCP port given as an argument: decimal, 1..65535.
 * @return false when @p text is not one (nothing is guessed).
 */
bool example_desktop_port(const char *text, uint16_t *port);

#endif /* EXAMPLE_DESKTOP_H */
