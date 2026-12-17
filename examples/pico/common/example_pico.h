/**
 * @file example_pico.h
 * @brief What the Pico W examples share: starting the WiFi chip and joining the network of
 *        wifi_credentials.h (in each example's folder, a copy of wifi_credentials.example.h),
 *        the clock and the log.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef EXAMPLE_PICO_H
#define EXAMPLE_PICO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** @brief How long example_pico_wifi_join() waits to join. */
#define EXAMPLE_PICO_JOIN_TIMEOUT_MS 30000U

/** @brief How long example_pico_wifi_join() waits before trying again when the network
 *         refused, or wasn't found. */
#define EXAMPLE_PICO_JOIN_RETRY_MS 1000U

/** @brief How long the examples wait for a USB serial monitor at boot. */
#define EXAMPLE_PICO_USB_WAIT_MS 3000U

/**
 * @brief Start stdio (waiting up to EXAMPLE_PICO_USB_WAIT_MS for a USB monitor) and the WiFi
 *        chip, and join the network, trying again while the network refuses or isn't found,
 *        for up to EXAMPLE_PICO_JOIN_TIMEOUT_MS. Each change of the join's status is printed
 *        with the time it came; then the address, or why it could not join.
 * @return true once joined.
 */
bool example_pico_wifi_join(void);

/** @brief The board's address once joined ("192.168.100.24"), in @p text (@p size bytes,
 *         NUL-terminated). @return false before it has one. */
bool example_pico_address(char *text, size_t size);

/** @brief Milliseconds since boot (example_now_fn). */
uint32_t example_pico_now_ms(void);

/** @brief Print one line on the console (example_print_fn). */
void example_pico_print(void *ctx, const char *line);

#endif /* EXAMPLE_PICO_H */
