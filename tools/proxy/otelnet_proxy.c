/**
 * @file otelnet_proxy.c
 * @brief otelnet_proxy: a Telnet proxy that shows the traffic, for seeing how two Telnet
 *        implementations talk. A client connects to it, it connects to the server, and it
 *        passes every byte both ways unchanged while printing what each side sends, decoded
 *        (otelnet_trace.h).
 *
 * Usage: otelnet_proxy <listen port> <server host> <server port>
 *
 * The client connects to the listen port (0: any free one, printed at the start) instead of
 * to the server. The proxy listens on every IPv4 address of the machine, as the socket port
 * does. One session at a time: a client that comes while one runs is turned away, and the
 * proxy waits for the next once the session ends. It takes no part in the protocol, so the
 * two ends negotiate as they would without it; TCP urgent data (the Synch) reaches the other
 * side as ordinary data. It runs until it is stopped (Ctrl+C).
 *
 * Each line is a side's name and what it sent:
 *
 *     server: DO NAWS
 *     client: WILL NAWS
 *     client: SB NAWS 80x24
 *     client: "ls\r\n"
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

/*=======================================================================================
 * Includes
 *=======================================================================================*/

#include <stdio.h>
#include <stdlib.h>

#include "otelnet_socket.h"
#include "otelnet_trace.h"

/*=======================================================================================
 * Private Defines
 *=======================================================================================*/

/** @brief Bytes taken from a side at a time. */
#define PROXY_BUF 1024U

/** @brief The longest the connection to the server may take. */
#define PROXY_CONNECT_TIMEOUT_MS 5000U

/** @brief The longest wait for a client, or for input in a session. */
#define PROXY_WAIT_MS 1000U

/** @brief Clients that may wait to be accepted (or, during a session, to be turned away). */
#define PROXY_BACKLOG 4

/*=======================================================================================
 * Private Types
 *=======================================================================================*/

/** @brief A session's state. */
typedef enum {
  PROXY_OPEN = 0,    /**< Running. */
  PROXY_CLOSED,      /**< A side closed its connection. */
  PROXY_SEND_FAILED, /**< A side couldn't be sent to. */
  PROXY_WAIT_FAILED  /**< The wait for input failed. */
} proxy_state_t;

/*=======================================================================================
 * Private Function Prototypes
 *=======================================================================================*/

static bool proxy_port(const char *text, bool zero_ok, uint16_t *port);
static void proxy_session(otelnet_socket_conn_t *listener, otelnet_socket_conn_t *client,
                          const char *host, uint16_t port);
static proxy_state_t proxy_pass(const otelnet_io_t *from, const otelnet_io_t *to,
                                otelnet_trace_t *tr);
static void proxy_line(void *ctx, const char *line);

/*=======================================================================================
 * Main
 *=======================================================================================*/

int main(int argc, char **argv) {
  int status = 0;
  uint16_t listen_port = 0U;
  uint16_t port = 0U;
  otelnet_socket_conn_t listener;

  otelnet_socket_init(&listener);
  if (argc != 4 || !proxy_port(argv[1], true, &listen_port) ||
      !proxy_port(argv[3], false, &port)) {
    (void)fprintf(stderr, "usage: otelnet_proxy <listen port> <server host> <server port>\n"
                          "  A Telnet proxy that shows the traffic: connect the client to the\n"
                          "  listen port (0: any free one), and it passes the session to the\n"
                          "  server, printing what each side sends.\n");
    status = 2;
  } else if (otelnet_socket_listen(&listener, listen_port, PROXY_BACKLOG) != OTELNET_OK) {
    (void)fprintf(stderr, "otelnet_proxy: can't listen on port %u\n", (unsigned)listen_port);
    status = 1;
  } else {
    (void)printf("proxy: listening on port %u, for %s port %u\n",
                 (unsigned)otelnet_socket_port(&listener), argv[2], (unsigned)port);
    (void)fflush(stdout);
    for (;;) {
      otelnet_socket_conn_t client;

      otelnet_socket_init(&client);
      if (otelnet_socket_accept(&listener, PROXY_WAIT_MS, &client) == 1) {
        proxy_session(&listener, &client, argv[2], port);
      }
    }
  }
  otelnet_socket_close(&listener);

  return status;
}

/*=======================================================================================
 * Private Functions
 *=======================================================================================*/

/** @brief A TCP port from @p text: 1..65535, or 0 too when @p zero_ok. */
static bool proxy_port(const char *text, bool zero_ok, uint16_t *port) {
  char *end = NULL;
  unsigned long value = strtoul(text, &end, 10);
  bool ok = (text[0] >= '0' && text[0] <= '9') && (end != NULL) && (*end == '\0') &&
            (value <= 65535UL) && (zero_ok || value > 0UL);

  if (ok) {
    *port = (uint16_t)value;
  }

  return ok;
}

/**
 * @brief One session: connect to the server, then pass each side's bytes to the other and
 *        trace them, until a side closes. Clients that come meanwhile are turned away.
 */
static void proxy_session(otelnet_socket_conn_t *listener, otelnet_socket_conn_t *client,
                          const char *host, uint16_t port) {
  otelnet_socket_conn_t server;

  otelnet_socket_init(&server);
  (void)printf("proxy: a client connected\n");
  if (otelnet_socket_connect(&server, host, port, PROXY_CONNECT_TIMEOUT_MS) != OTELNET_OK) {
    (void)printf("proxy: can't connect to %s port %u: the client is let go\n", host,
                 (unsigned)port);
  } else {
    otelnet_socket_conn_t *conns[3];
    otelnet_io_t client_io;
    otelnet_io_t server_io;
    otelnet_trace_t client_trace;
    otelnet_trace_t server_trace;
    proxy_state_t state = PROXY_OPEN;
    const char *from = "client";
    const char *to = "server";

    (void)printf("proxy: connected to %s port %u\n", host, (unsigned)port);
    (void)fflush(stdout);
    conns[0] = listener;
    conns[1] = client;
    conns[2] = &server;
    /* No protocol attached: the bytes go through as they are. */
    otelnet_socket_attach(client, NULL, &client_io);
    otelnet_socket_attach(&server, NULL, &server_io);
    otelnet_trace_init(&client_trace, "client", proxy_line, NULL);
    otelnet_trace_init(&server_trace, "server", proxy_line, NULL);
    while (state == PROXY_OPEN) {
      if (otelnet_socket_wait_any(conns, 3U, PROXY_WAIT_MS) < 0) {
        state = PROXY_WAIT_FAILED;
      } else {
        if (listener->ready && otelnet_socket_refuse_waiting(listener) > 0) {
          (void)printf("proxy: turned a client away: a session is running\n");
        }
        if (client->ready) {
          from = "client";
          to = "server";
          state = proxy_pass(&client_io, &server_io, &client_trace);
        }
        if (state == PROXY_OPEN && server.ready) {
          from = "server";
          to = "client";
          state = proxy_pass(&server_io, &client_io, &server_trace);
        }
      }
    }
    otelnet_trace_end(&client_trace);
    otelnet_trace_end(&server_trace);
    if (state == PROXY_CLOSED) {
      (void)printf("proxy: the %s closed the connection: the session ends\n", from);
    } else if (state == PROXY_SEND_FAILED) {
      (void)printf("proxy: the %s can't be sent to: the session ends\n", to);
    } else {
      (void)printf("proxy: the wait for input failed: the session ends\n");
    }
  }
  (void)fflush(stdout);
  otelnet_socket_close(&server);
  otelnet_socket_close(client);
}

/**
 * @brief Take what one side has received, trace it and send it to the other side.
 *
 * @return @c PROXY_OPEN, or how the session ends: @c PROXY_CLOSED when the side has closed,
 *         @c PROXY_SEND_FAILED when the other side can't be sent to.
 */
static proxy_state_t proxy_pass(const otelnet_io_t *from, const otelnet_io_t *to,
                                otelnet_trace_t *tr) {
  uint8_t buf[PROXY_BUF];
  int32_t n = from->recv(from->ctx, buf, sizeof(buf));
  proxy_state_t state = PROXY_OPEN;

  if (n > 0) {
    otelnet_trace_feed(tr, buf, (size_t)n);
    if (to->send(to->ctx, buf, (size_t)n) < 0) {
      state = PROXY_SEND_FAILED;
    }
  } else if (n < 0) {
    state = PROXY_CLOSED;
  } else {
    /* Nothing yet. */
  }

  return state;
}

/** @brief A trace line to the standard output, at once. */
static void proxy_line(void *ctx, const char *line) {
  (void)ctx;
  (void)printf("%s\n", line);
  (void)fflush(stdout);
}

/*################################### END OF FILE ######################################*/
