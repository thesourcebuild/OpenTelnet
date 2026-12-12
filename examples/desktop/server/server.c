/**
 * @file server.c
 * @brief OpenTelnet example: a Telnet server on the desktop (POSIX sockets, Winsock) that
 *        serves one client at a time; the next ones wait in the listen backlog.
 *
 * Each client gets the example session (examples/common/example_session.h): a line echo
 * with every option OpenTelnet implements, @c info showing what its terminal told the
 * server. Every event is logged here.
 *
 *     otelnet_example_server [port]        (2323 when left out)
 *     telnet localhost 2323
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>

#include "example_desktop.h"
#include "example_session.h"
#include "otelnet_socket.h"

/** @brief The longest one wait: the loop gets back to its work at least this often. */
#define LOOP_WAIT_MS 1000U

/** @brief The listen backlog: clients waiting while one is served. */
#define BACKLOG 4

int main(int argc, char *argv[]) {
  static example_session_t session; /* about 3 KB: kept off the stack */
  otelnet_socket_conn_t listener;
  uint16_t port = EXAMPLE_DEFAULT_PORT;
  int rc = 0;

  if (argc > 1 && !example_desktop_port(argv[1], &port)) {
    (void)fprintf(stderr, "Invalid port '%s' (expected 1..65535)\n", argv[1]);
    rc = 1;
  } else if (otelnet_socket_listen(&listener, port, BACKLOG) != OTELNET_OK) {
    (void)fprintf(stderr, "Could not listen on port %u\n", (unsigned)port);
    rc = 1;
  } else {
    (void)printf("OpenTelnet example server on port %u (telnet localhost %u)\n", (unsigned)port,
                 (unsigned)port);
    (void)fflush(stdout);
    for (;;) {
      otelnet_socket_conn_t conn;

      if (otelnet_socket_accept(&listener, LOOP_WAIT_MS, &conn) == 1) {
        otelnet_io_t io;

        example_desktop_print(NULL, "Client connected");
        otelnet_socket_attach(&conn, &session.srv.t, &io);
        if (example_session_start(&session, &io, example_desktop_print, NULL,
                                  example_desktop_now_ms, NULL) == OTELNET_OK) {
          while ((otelnet_socket_wait(&conn, LOOP_WAIT_MS) >= 0) &&
                 (example_session_poll(&session) == OTELNET_OK)) {
            /* The session answers whatever came. */
          }
        }
        otelnet_socket_close(&conn);
        example_desktop_print(NULL, "Client gone");
      }
    }
  }

  return rc;
}
