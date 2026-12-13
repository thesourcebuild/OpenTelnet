/**
 * @file main.c
 * @brief OpenTelnet example on the Pico W / Pico 2 W: a Telnet client on the USB console.
 *        The console is bridged to a Telnet host (CLIENT_HOST below): what the host sends is
 *        shown, and what is typed in the serial terminal goes to it, through the client
 *        session (examples/common/example_client.h). Ctrl-] opens the telnet> prompt.
 *
 * A serial console can't report its window size, so the usual 80x24 is offered. Copy
 * wifi_credentials.example.h to wifi_credentials.h and set your network, and set the host
 * below.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "example_client.h"
#include "example_pico.h"
#include "otelnet_pico_w.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"

/* The Telnet host the client connects to (an address or a name; not a credential). */
#define CLIENT_HOST "192.168.1.10"
#define CLIENT_PORT 2323U

/* Take a subnegotiation for an option offered but not yet agreed, as BSD telnet does: for
 * hosts that send SEND without answering our WILL, such as telnetlib3's server. */
#define CLIENT_SB_WHILE_ASKED false

#define CONNECT_TIMEOUT_MS 10000U

static uint8_t s_ring[TCP_WND];
static otelnet_pico_conn_t s_conn;
static example_client_t s_client;

/** @brief A key typed in the serial terminal, or -1 (never waits). */
static int32_t console_read_key(void *ctx) {
  int c = getchar_timeout_us(0U);

  (void)ctx;

  return (c >= 0) ? (int32_t)c : -1;
}

/** @brief Bytes as they are: no LF to CR LF on the way (the host's CR LF is kept). */
static void console_write(void *ctx, const uint8_t *buf, size_t len) {
  (void)ctx;
  for (size_t i = 0U; i < len; i++) {
    (void)putchar_raw(buf[i]);
  }
}

int main(void) {
  int rc = 1;

  if (!example_pico_wifi_join()) {
    printf("Could not join the WiFi network\n");
  } else {
    int32_t connected = OTELNET_ERR;

    otelnet_pico_init(&s_conn, s_ring, sizeof(s_ring));
    if (otelnet_pico_connect(&s_conn, CLIENT_HOST, CLIENT_PORT, CONNECT_TIMEOUT_MS) ==
        OTELNET_OK) {
      do {
        OTELNET_PICO_POLL(); /* lwIP's work, when the main loop runs it */
        connected = otelnet_pico_connect_poll(&s_conn);
      } while (connected == 0);
    }
    if (connected != 1) {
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
      otelnet_pico_attach(&s_conn, &s_client.cli.t, &io);
      if (example_client_start(&s_client, &io, &console, &config, example_pico_now_ms) ==
          OTELNET_OK) {
        rc = 0;
        do {
          OTELNET_PICO_POLL(); /* lwIP's work, when the main loop runs it */
        } while (example_client_poll(&s_client) == OTELNET_OK); /* bytes both ways */
      }
      otelnet_pico_close(&s_conn);
      printf("\nConnection closed.\n");
    }
    cyw43_arch_deinit();
  }

  return rc;
}
