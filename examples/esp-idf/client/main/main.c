/**
 * @file main.c
 * @brief OpenTelnet example on ESP-IDF: a Telnet client on the board's console. The console
 *        UART is bridged to a Telnet host (client_config.h): what the host sends is shown, and
 *        what is typed in the serial terminal goes to it, through the client session
 *        (examples/common/example_client.h). Ctrl-] opens the telnet> prompt.
 *
 * A serial console can't report its window size, so the usual 80x24 is offered. Copy
 * main/wifi_credentials.example.h to main/wifi_credentials.h and set your network, set the
 * host in main/client_config.h, then: idf.py build flash monitor.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "driver/uart.h"
#include "sdkconfig.h"

#include "client_config.h"
#include "example_client.h"
#include "example_idf.h"
#include "otelnet_socket.h"

#if !CONFIG_ESP_CONSOLE_UART
#error "This example reads its keys from the console UART (CONFIG_ESP_CONSOLE_UART)"
#endif

/** @brief The console's UART. */
#define CONSOLE_UART ((uart_port_t)CONFIG_ESP_CONSOLE_UART_NUM)

/** @brief How long the loop waits on the host before it looks at the keyboard again. */
#define KEY_POLL_MS 20U

#define CONNECT_TIMEOUT_MS 10000U

/** @brief The client session: about 1.5 KB, kept off the task's stack. */
static example_client_t s_client;

/** @brief A key typed in the serial terminal, or -1 (never waits). */
static int32_t console_read_key(void *ctx) {
  uint8_t key;

  (void)ctx;

  return (uart_read_bytes(CONSOLE_UART, &key, 1U, 0) == 1) ? (int32_t)key : -1;
}

static void console_write(void *ctx, const uint8_t *buf, size_t len) {
  (void)ctx;
  (void)uart_write_bytes(CONSOLE_UART, buf, len);
}

void app_main(void) {
  otelnet_socket_conn_t conn;

  /* The console UART is set up already; the driver gives reads that don't wait. */
  ESP_ERROR_CHECK(uart_driver_install(CONSOLE_UART, 256, 0, 0, NULL, 0));
  if (!example_idf_wifi_join()) {
    printf("Could not join the WiFi network\n");
  } else if (otelnet_socket_connect(&conn, CLIENT_HOST, CLIENT_PORT, CONNECT_TIMEOUT_MS) !=
             OTELNET_OK) {
    printf("Could not connect to %s port %u\n", CLIENT_HOST, (unsigned)CLIENT_PORT);
  } else {
    example_console_t console;
    example_client_config_t config;
    otelnet_io_t io;

    printf("Connected to %s. The escape key is Ctrl-].\n", CLIENT_HOST);
    console.read_key = console_read_key;
    console.write = console_write;
    console.ctx = NULL;
    (void)memset(&config, 0, sizeof(config));
    config.term = "VT100";
    config.width = 80U;
    config.height = 24U;
    config.sb_while_asked = CLIENT_SB_WHILE_ASKED;
    otelnet_socket_attach(&conn, &s_client.cli.t, &io);
    if (example_client_start(&s_client, &io, &console, &config, example_idf_now_ms) ==
        OTELNET_OK) {
      while ((otelnet_socket_wait(&conn, KEY_POLL_MS) >= 0) &&
             (example_client_poll(&s_client) == OTELNET_OK)) {
        /* The session moves bytes both ways. */
      }
    }
    otelnet_socket_close(&conn);
    printf("\nConnection closed.\n");
  }
}
