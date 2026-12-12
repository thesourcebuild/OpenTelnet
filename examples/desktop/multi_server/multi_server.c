/**
 * @file multi_server.c
 * @brief OpenTelnet example: a Telnet server on the desktop that serves several clients at
 *        once, in one thread.
 *
 * Each client has its own connection, its own memory (inside its example_session_t) and its
 * own handler; one loop waits on all of them and on the listening socket with
 * otelnet_socket_wait_any(). A resize or a command from one client reaches only its own
 * session (the log shows which, as "[n]"). When every place is taken, new clients are turned
 * away.
 *
 *     otelnet_example_multi_server [port]  (2323 when left out)
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>

#include "example_desktop.h"
#include "example_session.h"
#include "otelnet_socket.h"

/** @brief The clients served at once. */
#define SESSIONS 4U

/** @brief The longest one wait: the loop gets back to its work at least this often. */
#define LOOP_WAIT_MS 1000U

/** @brief The listen backlog. */
#define BACKLOG 4

static example_session_t s_sessions[SESSIONS];
static otelnet_socket_conn_t s_conns[SESSIONS];
static char s_prefixes[SESSIONS][8];

static void serve_new_client(otelnet_socket_conn_t *listener);

int main(int argc, char *argv[]) {
  otelnet_socket_conn_t listener;
  /* The listening socket, then every place, used or not (an unused one is never ready). */
  otelnet_socket_conn_t *waits[SESSIONS + 1U];
  uint16_t port = EXAMPLE_DEFAULT_PORT;
  int rc = 0;

  waits[0] = &listener;
  for (size_t i = 0U; i < SESSIONS; i++) {
    otelnet_socket_init(&s_conns[i]);
    (void)snprintf(s_prefixes[i], sizeof(s_prefixes[i]), "[%u] ", (unsigned)(i + 1U));
    waits[i + 1U] = &s_conns[i];
  }
  if (argc > 1 && !example_desktop_port(argv[1], &port)) {
    (void)fprintf(stderr, "Invalid port '%s' (expected 1..65535)\n", argv[1]);
    rc = 1;
  } else if (otelnet_socket_listen(&listener, port, BACKLOG) != OTELNET_OK) {
    (void)fprintf(stderr, "Could not listen on port %u\n", (unsigned)port);
    rc = 1;
  } else {
    (void)printf("OpenTelnet example multi-session server on port %u, %u clients at once\n",
                 (unsigned)port, (unsigned)SESSIONS);
    (void)fflush(stdout);
    for (;;) {
      if (otelnet_socket_wait_any(waits, SESSIONS + 1U, LOOP_WAIT_MS) > 0) {
        if (listener.ready) {
          serve_new_client(&listener);
        }
        for (size_t i = 0U; i < SESSIONS; i++) {
          if (s_conns[i].ready && example_session_poll(&s_sessions[i]) != OTELNET_OK) {
            otelnet_socket_close(&s_conns[i]);
            example_log_line(&s_sessions[i].log, "client gone");
          }
        }
      }
    }
  }

  return rc;
}

/** @brief A client waits: it gets a free place, or is turned away when none is left. */
static void serve_new_client(otelnet_socket_conn_t *listener) {
  size_t free_place = SESSIONS;

  for (size_t i = 0U; i < SESSIONS && free_place == SESSIONS; i++) {
    if (s_conns[i].fd == OTELNET_SOCKET_INVALID) {
      free_place = i;
    }
  }
  if (free_place == SESSIONS) {
    (void)printf("Every place is taken: %d client(s) turned away\n",
                 (int)otelnet_socket_refuse_waiting(listener));
    (void)fflush(stdout);
  } else if (otelnet_socket_accept(listener, 0U, &s_conns[free_place]) == 1) {
    example_session_t *s = &s_sessions[free_place];
    otelnet_io_t io;

    otelnet_socket_attach(&s_conns[free_place], &s->srv.t, &io);
    if (example_session_start(s, &io, example_desktop_print, NULL, example_desktop_now_ms,
                              s_prefixes[free_place]) == OTELNET_OK) {
      example_log_line(&s->log, "client connected");
    } else {
      otelnet_socket_close(&s_conns[free_place]);
    }
  } else {
    /* The client left before it was accepted. */
  }
}
