/**
 * @file main.c
 * @brief OpenTelnet example on the Pico W / Pico 2 W: a Telnet server that runs one session
 *        at a time. A client that comes while a session runs waits while the session's client
 *        is probed: one that dropped the connection (the same user reconnecting after an
 *        outage, say) answers with a reset and the newcomer takes over; one still there keeps
 *        the session, and the newcomer is turned away (otelnet_pico_server_t).
 *
 * Each client gets the example session (examples/common/example_session.h): a line echo with
 * every option OpenTelnet implements, @c info showing what its terminal told the server.
 * Every event is logged on the USB console. Copy wifi_credentials.example.h to
 * wifi_credentials.h and set your network; then telnet <the board's address> 2323.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>

#include "example_pico.h"
#include "example_session.h"
#include "otelnet_pico_w.h"
#include "pico/cyw43_arch.h"

#define EXAMPLE_PORT 2323U

/** @brief Bytes received and not yet decoded: TCP_WND always has room. */
static uint8_t s_ring[TCP_WND];
static otelnet_pico_conn_t s_conn;
static otelnet_pico_server_t s_server;
static example_session_t s_session;

int main(void) {
  int rc = 1; /* main() returns only when the server could not start */

  if (!example_pico_wifi_join()) {
    printf("Could not join the WiFi network\n");
  } else {
    otelnet_pico_init(&s_conn, s_ring, sizeof(s_ring));
    if (otelnet_pico_server_start(&s_server, EXAMPLE_PORT, &s_conn) != OTELNET_OK) {
      printf("Could not listen on port %u\n", (unsigned)EXAMPLE_PORT);
    } else {
      bool session = false;

      printf("OpenTelnet example server on port %u\n", (unsigned)EXAMPLE_PORT);
      for (;;) {
        int32_t ev;

        OTELNET_PICO_POLL(); /* lwIP's work, when the main loop runs it */
        ev = otelnet_pico_server_poll(&s_server);

        if (ev == OTELNET_PICO_CONNECTED) {
          otelnet_io_t io;

          printf("Client connected\n");
          otelnet_pico_attach(&s_conn, &s_session.srv.t, &io);
          session = (example_session_start(&s_session, &io, example_pico_print, NULL,
                                           example_pico_now_ms, NULL) == OTELNET_OK);
          if (!session) {
            otelnet_pico_close(&s_conn);
          }
        } else if (ev == OTELNET_PICO_REFUSED) {
          printf("A client was turned away: the session's client is still there\n");
        } else {
          /* Nothing new. */
        }
        if (session && example_session_poll(&s_session) != OTELNET_OK) {
          /* Closed: the next client (one waiting, say) can take the session. */
          otelnet_pico_close(&s_conn);
          session = false;
          printf("Client gone\n");
        }
      }
    }
    cyw43_arch_deinit();
  }

  return rc;
}
