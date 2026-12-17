/**
 * @file otelnet_pico_w.h
 * @brief OpenTelnet's port for the Pico W and Pico 2 W (lwIP's raw API, with the cyw43
 *        architecture): a connection's I/O, a server that runs one session at a time, and
 *        connecting as a client.
 *
 * **Threading.** The application links one of two cyw43 architectures, and its main loop
 * calls @c OTELNET_PICO_POLL() on each pass, which suits both:
 * - @c pico_cyw43_arch_lwip_poll: lwIP and the WiFi driver run only when the main loop polls
 *   (@c OTELNET_PICO_POLL() is @c cyw43_arch_poll()), so their callbacks run inside it. The
 *   main loop never blocks for long: while it does, no packet is taken and no timer runs. A
 *   send that waits for room polls itself.
 * - @c pico_cyw43_arch_lwip_threadsafe_background: they run in the background, from an
 *   interrupt, whatever the main loop does (@c OTELNET_PICO_POLL() does nothing). A send
 *   that waits for room tries again as the acknowledgements come in.
 *
 * Either way the port shares each connection's state with lwIP's callbacks under the lwIP
 * lock (@c cyw43_arch_lwip_begin() / @c _end(), which cost next to nothing when polling), and
 * its functions take the lock themselves: call them from the main loop, never from an lwIP
 * callback, except @c otelnet_pico_take(), which an application's own accept callback calls.
 *
 * **Receiving.** Received bytes wait in a ring, the caller's memory, until the connection
 * decodes them; the receive window reopens only as they are taken. A ring of @c TCP_WND
 * bytes always has room. With a smaller one, the rest of a packet that doesn't fit stays in
 * lwIP's buffer and moves in as the ring drains; meanwhile lwIP holds back the next packet
 * and delivers it again later. There is no wait function: the main loop never blocks, and
 * calls @c otelnet_available() on each pass (@c otelnet_pending() says whether input is
 * waiting).
 *
 * **Sending.** A send waits for room in lwIP's send buffer, but gives up once the whole call
 * has taken @c OTELNET_PICO_SEND_DEADLINE_MS, progress or not. The connection's flush pushes
 * the queued output out (@c tcp_output()), so OpenTelnet's replies leave at once.
 *
 * **One session at a time** (@c otelnet_pico_server_t): a client that comes while the session
 * runs waits, and the session's client is probed with a Telnet NOP. A client that dropped the
 * connection (typically the same user, reconnecting after an outage) answers with a reset,
 * which ends its session, and the waiting client takes over. One still there keeps the
 * session, and the waiting client is turned away after @c OTELNET_PICO_TAKEOVER_MS.
 * @code
 *   static uint8_t ring[TCP_WND];
 *   static otelnet_pico_conn_t conn;
 *   static otelnet_pico_server_t server;
 *
 *   otelnet_pico_init(&conn, ring, sizeof(ring));
 *   (void)otelnet_pico_server_start(&server, 2323U, &conn);
 *   for (;;) {
 *     if (otelnet_pico_server_poll(&server) == OTELNET_PICO_CONNECTED) {
 *       otelnet_pico_attach(&conn, &srv.t, &io);
 *       (void)otelnet_server_init(&srv, &io, &mem);
 *       (void)otelnet_server_negotiate(&srv);
 *     }
 *     ... while the session runs: otelnet_available(&srv.t); when it returns OTELNET_ERR,
 *         otelnet_pico_close(&conn) (the next waiting client then takes over) ...
 *   }
 * @endcode
 *
 * **Many sessions:** the application's own accept callback gives each new connection a free
 * @c otelnet_pico_conn_t (@c otelnet_pico_take()), each with its own ring.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef OTELNET_PICO_W_H
#define OTELNET_PICO_W_H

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

#include "lwip/ip_addr.h"
#include "lwip/tcp.h"
#include "otelnet_core.h"
#include "pico/cyw43_arch.h"

/*=======================================================================================
 * Public Defines
 *=======================================================================================*/

/**
 * @brief The main loop's call on each pass: lwIP's and the WiFi driver's pending work, with
 *        @c pico_cyw43_arch_lwip_poll (@c cyw43_arch_poll()); nothing with
 *        @c pico_cyw43_arch_lwip_threadsafe_background, where it runs in the background. So
 *        one main loop serves both architectures. The SDK sets @c PICO_CYW43_ARCH_POLL with
 *        the poll architecture.
 */
#if defined(PICO_CYW43_ARCH_POLL) && PICO_CYW43_ARCH_POLL
#define OTELNET_PICO_POLL() cyw43_arch_poll()
#else
#define OTELNET_PICO_POLL() ((void)0)
#endif

#ifndef OTELNET_PICO_SEND_DEADLINE_MS
/** @brief The longest one send call may take, progress or not (a peer that stops reading). */
#define OTELNET_PICO_SEND_DEADLINE_MS 5000U
#endif

#ifndef OTELNET_PICO_KEEPALIVE_IDLE_MS
/** @brief TCP keepalive: silence before the first probe. */
#define OTELNET_PICO_KEEPALIVE_IDLE_MS 60000U
#endif

#ifndef OTELNET_PICO_KEEPALIVE_INTERVAL_MS
/** @brief TCP keepalive: time between unanswered probes (needs @c LWIP_TCP_KEEPALIVE). */
#define OTELNET_PICO_KEEPALIVE_INTERVAL_MS 10000U
#endif

#ifndef OTELNET_PICO_KEEPALIVE_COUNT
/** @brief TCP keepalive: unanswered probes before the connection is dropped (needs
 *         @c LWIP_TCP_KEEPALIVE). */
#define OTELNET_PICO_KEEPALIVE_COUNT 3U
#endif

#ifndef OTELNET_PICO_TAKEOVER_MS
/** @brief How long a client waits for the session while the session's client is probed. */
#define OTELNET_PICO_TAKEOVER_MS 2000U
#endif

/** @defgroup OTelnet_Pico_Poll What otelnet_pico_server_poll() reports
 *  @{
 */
#define OTELNET_PICO_NONE      0 /**< Nothing new. */
#define OTELNET_PICO_CONNECTED 1 /**< A client has the session: attach it, start the session. */
#define OTELNET_PICO_REFUSED   2 /**< The session's client is still there: the waiting one
                                      was turned away. */
/** @} */

/*=======================================================================================
 * Public Types
 *=======================================================================================*/

/** @brief A connection, and its receive ring. Fields are internal. */
typedef struct {
  struct tcp_pcb *pcb;  /**< The connection, or NULL once it reset (lwIP lock). */
  uint8_t *ring;        /**< Received bytes not yet decoded: the caller's memory. */
  size_t ring_size;     /**< Its size. */
  size_t head;          /**< The oldest byte (lwIP lock). */
  size_t count;         /**< Bytes in the ring (lwIP lock). */
  struct pbuf *held;    /**< A packet not all in the ring yet (it is full), or NULL (lwIP lock). */
  uint16_t held_off;    /**< Its bytes already in the ring (lwIP lock). */
  bool peer_closed;     /**< The peer closed its side (lwIP lock). */
  bool open;            /**< Taken, or connecting, and not yet closed (lwIP lock). */
  uint8_t state;        /**< Connecting as a client: where it is (lwIP lock). */
  ip_addr_t addr;       /**< Connecting: the address. */
  uint16_t port;        /**< Connecting: the port. */
  const char *host;     /**< Connecting: the name being resolved (the caller's). */
  uint32_t start_ms;    /**< Connecting: when it began. */
  uint32_t timeout_ms;  /**< Connecting: how long it may take. */
  otelnet_t *t;         /**< The connection on it (@c otelnet_pico_attach()), or NULL. */
} otelnet_pico_conn_t;

/** @brief A server that runs one session at a time. Fields are internal. */
typedef struct {
  struct tcp_pcb *listen_pcb; /**< The listening connection (lwIP lock). */
  otelnet_pico_conn_t *conn;  /**< The session's connection. */
  struct tcp_pcb *waiting;    /**< A client waiting for the session, or NULL (lwIP lock). */
  uint32_t waiting_ms;        /**< When it came (lwIP lock). */
  bool probe_due;             /**< The session's client is still to be probed (lwIP lock). */
  bool arrived;               /**< A client took the free session (lwIP lock). */
  const uint8_t *busy;        /**< What a client turned away gets, or NULL. */
  size_t busy_len;            /**< Its length. */
} otelnet_pico_server_t;

/*=======================================================================================
 * Public Function Prototypes
 *=======================================================================================*/

/**
 * @brief Prepare an unused connection with its receive ring (the caller's memory, kept for
 *        every connection it carries).
 */
void otelnet_pico_init(otelnet_pico_conn_t *conn, uint8_t *ring, size_t ring_size);

/**
 * @brief Take a new connection: from an accept callback (lwIP context, lock held), so its
 *        callbacks are in place before lwIP can report anything for it. No Nagle delay,
 *        keepalive.
 * @return false when @p conn is in use (the caller refuses the connection).
 */
bool otelnet_pico_take(otelnet_pico_conn_t *conn, struct tcp_pcb *pcb);

/**
 * @brief Attach the connection @p t to @p conn: fill @p io for @c otelnet_init() (or a role's
 *        init), and keep @p t for the close and the server's probe. @p t need not be
 *        initialised yet.
 */
void otelnet_pico_attach(otelnet_pico_conn_t *conn, otelnet_t *t, otelnet_io_t *io);

/**
 * @brief The address of @p conn's peer ("192.168.100.5"), in @p text (@p size bytes,
 *        NUL-terminated; 46 hold any address).
 * @return true when @p conn has a peer and @p text was set.
 */
bool otelnet_pico_peer_address(otelnet_pico_conn_t *conn, char *text, size_t size);

/**
 * @brief Start connecting to @p host (a name, with @c LWIP_DNS, or an address) on @p port.
 *        @p host must stay valid until the connection is made or has failed.
 * @return @c OTELNET_OK when it started (then call @c otelnet_pico_connect_poll()), or
 *         @c OTELNET_ERR.
 */
int8_t otelnet_pico_connect(otelnet_pico_conn_t *conn, const char *host, uint16_t port,
                            uint32_t timeout_ms);

/**
 * @brief Where the connect started by @c otelnet_pico_connect() is.
 * @return 1 when connected, 0 while it goes on, or @c OTELNET_ERR when it failed or took
 *         longer than its timeout (the connection is then closed).
 */
int32_t otelnet_pico_connect_poll(otelnet_pico_conn_t *conn);

/**
 * @brief End the connection attached to @p conn (@c otelnet_end()), close it, and drop the
 *        input still queued. That input is acknowledged first, so lwIP sends the output still
 *        queued and a FIN rather than a reset (input that comes after the close still gets
 *        one: lwIP's rule). Safe to call on an unused one.
 */
void otelnet_pico_close(otelnet_pico_conn_t *conn);

/**
 * @brief Listen on @p port (every address), with @p conn (prepared by
 *        @c otelnet_pico_init()) for the session. Works before WiFi is up, and across a
 *        rejoin. A failed start leaves nothing behind, so it can simply be retried.
 * @return @c OTELNET_OK or @c OTELNET_ERR.
 */
int8_t otelnet_pico_server_start(otelnet_pico_server_t *s, uint16_t port,
                                 otelnet_pico_conn_t *conn);

/**
 * @brief Run the server's rule (see the file's description); call it on every pass of the
 *        main loop.
 * @return @c OTELNET_PICO_NONE, @c OTELNET_PICO_CONNECTED or @c OTELNET_PICO_REFUSED.
 */
int32_t otelnet_pico_server_poll(otelnet_pico_server_t *s);

/** @brief Stop listening, and turn away a client still waiting. The session is not touched. */
void otelnet_pico_server_stop(otelnet_pico_server_t *s);

/**
 * @brief Set what a client the server turns away gets before its connection closes ("Busy:
 *        another client has the serial port\r\n"), sent as it is; NULL for nothing (the
 *        default). Kept by pointer. Call it after @c otelnet_pico_server_start(), which
 *        clears it.
 */
void otelnet_pico_server_set_busy(otelnet_pico_server_t *s, const uint8_t *text, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* OTELNET_PICO_W_H */

/*################################### END OF FILE ######################################*/
