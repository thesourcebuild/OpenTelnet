/**
 * @file example_idf.h
 * @brief What the ESP-IDF examples share: joining the WiFi network of wifi_credentials.h (in
 *        each example's main/, a copy of wifi_credentials.example.h), the clock and the log.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef EXAMPLE_IDF_H
#define EXAMPLE_IDF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** @brief How long example_idf_wifi_join() waits for an address. */
#define EXAMPLE_IDF_JOIN_TIMEOUT_MS 30000U

/**
 * @brief Start NVS, the network stack and WiFi as a station, and join the network; print the
 *        address. WiFi reconnects by itself after a drop.
 * @return true once the board has an address, false when it got none in time.
 */
bool example_idf_wifi_join(void);

/** @brief Milliseconds since boot (example_now_fn). */
uint32_t example_idf_now_ms(void);

/** @brief The board's address once joined ("192.168.100.24"), in @p text (@p size bytes,
 *         NUL-terminated). @return false before it has one. */
bool example_idf_address(char *text, size_t size);

/** @brief Print one line on the console (example_print_fn). */
void example_idf_print(void *ctx, const char *line);

#endif /* EXAMPLE_IDF_H */
