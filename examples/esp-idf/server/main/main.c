/**
 * @file main.c
 * @brief OpenTelnet example on ESP-IDF: a Telnet server that serves one client at a time; a
 *        client that comes while a session runs is turned away.
 *
 * Each client gets the example session (examples/common/example_session.h): a line echo with
 * every option OpenTelnet implements, @c info showing what its terminal told the server.
 * Every event is logged on the console. Copy main/wifi_credentials.example.h to
 * main/wifi_credentials.h and set your network, then: idf.py build flash monitor, and
 * telnet <the board's address> 2323.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>

#include "example_idf.h"
#include "example_session.h"
#include "otelnet_socket.h"

/** @brief The TCP port served. */
#define EXAMPLE_PORT 2323U

/** @brief The longest one wait: the loop gets back to its work (turning clients away) at
 *         least this often. */
#define LOOP_WAIT_MS 1000U

/** @brief The session: about 3 KB, kept off the task's stack. */
static example_session_t s_session;

void app_main(void) {
  otelnet_socket_conn_t listener;

  if (!example_idf_wifi_join()) {
    printf("Could not join the WiFi network\n");
  } else if (otelnet_socket_listen(&listener, EXAMPLE_PORT, 1) != OTELNET_OK) {
    printf("Could not listen on port %u\n", (unsigned)EXAMPLE_PORT);
  } else {
    printf("OpenTelnet example server on port %u\n", (unsigned)EXAMPLE_PORT);
    for (;;) {
      otelnet_socket_conn_t conn;

      if (otelnet_socket_accept(&listener, LOOP_WAIT_MS, &conn) == 1) {
        otelnet_io_t io;

        printf("Client connected\n");
        otelnet_socket_attach(&conn, &s_session.srv.t, &io);
        if (example_session_start(&s_session, &io, example_idf_print, NULL, example_idf_now_ms,
                                  NULL) == OTELNET_OK) {
          while ((otelnet_socket_wait(&conn, LOOP_WAIT_MS) >= 0) &&
                 (example_session_poll(&s_session) == OTELNET_OK)) {
            int32_t turned = otelnet_socket_refuse_waiting(&listener);

            if (turned > 0) {
              printf("Turned away %d client(s): a session runs\n", (int)turned);
            }
          }
        }
        otelnet_socket_close(&conn);
        printf("Client gone\n");
      }
    }
  }
}
