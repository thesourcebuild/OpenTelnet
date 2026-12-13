/**
 * @file otelnet_socket.h
 * @brief OpenTelnet's socket port, for POSIX sockets, Winsock (Windows) and ESP-IDF's lwIP
 *        sockets: a connection's I/O, listening, accepting, connecting, and waiting for input
 *        on one connection or many.
 *
 * **Sockets.** Every socket the port opens is non-blocking, so receiving never waits: the
 * session loop waits with @c otelnet_socket_wait() (one connection) or
 * @c otelnet_socket_wait_any() (many, and a listening socket), which return at once while a
 * connection still has input to decode (@c otelnet_pending()). A send waits for room, but
 * gives up once the whole call has taken @c OTELNET_SOCKET_SEND_DEADLINE_MS, progress or not,
 * so a client that stops reading ends its session. A connected socket has no Nagle delay
 * (@c TCP_NODELAY), has TCP keepalive (a peer that vanished is dropped), never raises
 * @c SIGPIPE (a failed send returns @c OTELNET_ERR), and keeps urgent data in the stream
 * (@c SO_OOBINLINE): the DM of a Telnet Synch, sent as TCP urgent data, is decoded in its
 * place. No socket the port opens is inherited by a program the process starts
 * (close-on-exec; not inheritable on Windows).
 *
 * **No global state.** On Windows each socket the port opens holds its own Winsock
 * reference (@c WSAStartup), which @c otelnet_socket_close() gives back.
 *
 * **One connection at a time** (a server that serves clients one after another):
 * @code
 *   // The longest one wait: the loop gets back to its other work (timers, idle timeouts)
 *   // at least this often. The application's choice.
 *   #define LOOP_WAIT_MS 1000U
 *
 *   OTELNET_MEM_STATIC(mem, 256U, 64U, OTELNET_SERVER_SLOTS);
 *   otelnet_socket_conn_t listener;
 *   otelnet_socket_conn_t conn;
 *   otelnet_server_t srv;
 *   otelnet_io_t io;
 *
 *   (void)otelnet_socket_listen(&listener, 2323U, 4);
 *   for (;;) {
 *     // 0: nobody came within LOOP_WAIT_MS (wait again); OTELNET_ERR: the accept failed
 *     if (otelnet_socket_accept(&listener, LOOP_WAIT_MS, &conn) == 1) {
 *       otelnet_socket_attach(&conn, &srv.t, &io);
 *       (void)otelnet_server_init(&srv, &io, &mem);
 *       (void)otelnet_server_negotiate(&srv);
 *       while ((otelnet_socket_wait(&conn, LOOP_WAIT_MS) >= 0) &&
 *              (otelnet_available(&srv.t) >= 0)) {
 *         ... otelnet_read(&srv.t) while otelnet_available() is 1 ...
 *       }
 *       otelnet_socket_close(&conn);
 *     }
 *   }
 * @endcode
 *
 * **Many connections:** one @c otelnet_socket_conn_t, one connection and one
 * @c otelnet_mem_t per client, and one loop over @c otelnet_socket_wait_any(), with the
 * listening socket in the same wait.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef OTELNET_SOCKET_H
#define OTELNET_SOCKET_H

/* C++ detection */
#ifdef __cplusplus
extern "C" {
#endif

/*=======================================================================================
 * Includes
 *=======================================================================================*/

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "otelnet_core.h"

/*=======================================================================================
 * Public Defines
 *=======================================================================================*/

#ifndef OTELNET_SOCKET_SEND_DEADLINE_MS
/** @brief The longest one send call may take, progress or not (a peer that stops reading). */
#define OTELNET_SOCKET_SEND_DEADLINE_MS 5000U
#endif

#ifndef OTELNET_SOCKET_KEEPALIVE_IDLE_S
/** @brief TCP keepalive: silence before the first probe, in seconds. */
#define OTELNET_SOCKET_KEEPALIVE_IDLE_S 60U
#endif

#ifndef OTELNET_SOCKET_KEEPALIVE_INTERVAL_S
/** @brief TCP keepalive: time between unanswered probes, in seconds. */
#define OTELNET_SOCKET_KEEPALIVE_INTERVAL_S 10U
#endif

#ifndef OTELNET_SOCKET_KEEPALIVE_COUNT
/** @brief TCP keepalive: unanswered probes before the connection is dropped (Windows before
 *         10 version 1703 always sends 10). */
#define OTELNET_SOCKET_KEEPALIVE_COUNT 3U
#endif

#ifndef OTELNET_SOCKET_WAIT_MAX
/** @brief The most sockets one @c otelnet_socket_wait_any() call waits on (Winsock's
 *         default @c FD_SETSIZE). */
#define OTELNET_SOCKET_WAIT_MAX 64U
#endif

/** @brief How long @c otelnet_socket_accept() backs off after a failed accept. */
#define OTELNET_SOCKET_ACCEPT_BACKOFF_MS 100U

#if defined(_WIN32)
/** @brief A socket: a Winsock @c SOCKET. */
typedef uintptr_t otelnet_socket_fd_t;
/** @brief No socket (Winsock's @c INVALID_SOCKET). */
#define OTELNET_SOCKET_INVALID (~(otelnet_socket_fd_t)0)
#else
/** @brief A socket: a file descriptor. */
typedef int otelnet_socket_fd_t;
/** @brief No socket. */
#define OTELNET_SOCKET_INVALID (-1)
#endif

/*=======================================================================================
 * Public Types
 *=======================================================================================*/

/** @brief A socket the port opened: a connection, or a listening socket. */
typedef struct {
  otelnet_socket_fd_t fd; /**< The socket, or @c OTELNET_SOCKET_INVALID. */
  otelnet_t *t;           /**< The connection on it (@c otelnet_socket_attach()), or NULL. */
  bool ready;             /**< Set by @c otelnet_socket_wait_any(). */
} otelnet_socket_conn_t;

/*=======================================================================================
 * Public Function Prototypes
 *=======================================================================================*/

/**
 * @brief Mark @p conn unused (no socket), as an empty slot of a multi-session server.
 *        @c otelnet_socket_close() and the wait functions accept it.
 */
void otelnet_socket_init(otelnet_socket_conn_t *conn);

/**
 * @brief Open a listening socket on @p port, on every IPv4 address. Another process can't
 *        take the port meanwhile (@c SO_EXCLUSIVEADDRUSE on Windows), and a restarted
 *        server can listen again at once (@c SO_REUSEADDR elsewhere).
 *
 * @param[out] listener  The listening socket.
 * @param[in]  port      TCP port, or 0 for any free one (@c otelnet_socket_port() says which).
 * @param[in]  backlog   Clients that may wait to be accepted (1 or more).
 *
 * @return @c OTELNET_OK or @c OTELNET_ERR.
 */
int8_t otelnet_socket_listen(otelnet_socket_conn_t *listener, uint16_t port, int32_t backlog);

/** @brief The local TCP port of @p conn's socket (a listening one: the port it listens on),
 *         or 0 when it has none. */
uint16_t otelnet_socket_port(const otelnet_socket_conn_t *conn);

/**
 * @brief Accept a client, waiting up to @p timeout_ms for one. The connection is set up
 *        (non-blocking, @c TCP_NODELAY, keepalive) and has no protocol attached yet.
 *
 * @param[in,out] listener    The listening socket.
 * @param[in]     timeout_ms  The longest wait for a client; 0 only checks. A loop with other
 *                            work to do gives the longest it may be kept from it.
 * @param[out]    conn        The client's connection.
 *
 * @return 1 when @p conn holds a client, 0 when none came, or @c OTELNET_ERR when the accept
 *         failed (after @c OTELNET_SOCKET_ACCEPT_BACKOFF_MS, so a loop around it can't spin
 *         on an error that persists, such as running out of descriptors).
 */
int32_t otelnet_socket_accept(otelnet_socket_conn_t *listener, uint32_t timeout_ms,
                              otelnet_socket_conn_t *conn);

/**
 * @brief Close every client waiting on @p listener, without waiting: a single-session server
 *        turns away whoever comes while its session runs, instead of leaving them connected
 *        but unanswered.
 *
 * @return How many were turned away.
 */
int32_t otelnet_socket_refuse_waiting(otelnet_socket_conn_t *listener);

/**
 * @brief Connect to @p host (a name, or an IPv4 or IPv6 address) on @p port, trying each of
 *        its addresses until one connects or @p timeout_ms has passed. The connection is set
 *        up as @c otelnet_socket_accept() sets one up. Name resolution is the system's and
 *        is not bounded by @p timeout_ms.
 *
 * @param[out] conn        The connection.
 * @param[in]  host        The host.
 * @param[in]  port        TCP port (1 or more).
 * @param[in]  timeout_ms  The longest the connecting may take, counted once the name is
 *                         resolved; the first address is always tried. 0 only checks: each
 *                         address is tried once, without waiting, so only a connection made
 *                         at once (loopback's can be) succeeds.
 *
 * @return @c OTELNET_OK or @c OTELNET_ERR.
 */
int8_t otelnet_socket_connect(otelnet_socket_conn_t *conn, const char *host, uint16_t port,
                              uint32_t timeout_ms);

/**
 * @brief Attach the connection @p t to @p conn: fill @p io for @c otelnet_init() (or a role's
 *        init), and keep @p t for the wait functions and the close. @p t need not be
 *        initialised yet.
 */
void otelnet_socket_attach(otelnet_socket_conn_t *conn, otelnet_t *t, otelnet_io_t *io);

/**
 * @brief Wait until @p conn has input, or @p timeout_ms has passed. Returns at once while its
 *        connection has input left to decode (@c otelnet_pending()).
 *
 * @param[in] conn        The connection (or a listening socket: a client waiting).
 * @param[in] timeout_ms  The longest wait; 0 only checks.
 *
 * @return 1 when input is waiting (or the socket has failed or been closed by the peer: the
 *         next decoding call reports it), 0 on timeout, or @c OTELNET_ERR when the wait
 *         itself failed.
 */
int32_t otelnet_socket_wait(const otelnet_socket_conn_t *conn, uint32_t timeout_ms);

/**
 * @brief Wait until one of @p conns has input, or @p timeout_ms has passed, and set each
 *        one's @c ready. Returns at once for those whose connection has input left to
 *        decode. A listening socket is ready when a client waits to be accepted; an unused
 *        one (no socket) is never ready.
 *
 * @param[in,out] conns       The sockets (at most @c OTELNET_SOCKET_WAIT_MAX).
 * @param[in]     n           Their number.
 * @param[in]     timeout_ms  The longest wait.
 *
 * @return How many are ready (0 on timeout), or @c OTELNET_ERR for too many sockets or a
 *         failed wait.
 */
int32_t otelnet_socket_wait_any(otelnet_socket_conn_t *const conns[], size_t n,
                                uint32_t timeout_ms);

/**
 * @brief End the connection attached to @p conn (@c otelnet_end()), close its socket, and
 *        leave @p conn unused. Safe to call on an unused one.
 */
void otelnet_socket_close(otelnet_socket_conn_t *conn);

#ifdef __cplusplus
}
#endif

#endif /* OTELNET_SOCKET_H */

/*################################### END OF FILE ######################################*/
