/**
 * @file example_bridge.h
 * @brief The COM-PORT bridges' session: an RFC 2217 access server over one connection,
 *        passing data between the client and a serial port (the board's UART).
 *
 * The bridge offers WILL ECHO and WILL SGA (the server role), so a plain Telnet client works
 * in character mode without echoing locally, as with ser2net, and asks for BINARY both ways as
 * the session starts, so a plain client that agrees to it (PuTTY, telnet) passes data too; it
 * accepts COM-PORT (which asks for BINARY as well) for an RFC 2217 client. Data passes in each
 * direction only once BINARY is on in that direction, since the NVT rules would otherwise drop
 * NULs and add some: the serial port to the client needs our BINARY (until then the UART's
 * own buffer holds its data), the client to the serial port needs the client's (data that
 * comes before it, or from a client that refuses it, is dropped, and logged). The client's
 * FLOWCONTROL-SUSPEND stops what goes to it.
 *
 * Besides the events, the log says which kind of client it is (an RFC 2217 one, which sets
 * the serial port, or a plain Telnet one, at the settings it finds), each setting the client
 * changes, in words, and at the end what passed each way.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef EXAMPLE_BRIDGE_H
#define EXAMPLE_BRIDGE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "example_comport.h"
#include "example_log.h"
#include "otelnet.h"

#define EXAMPLE_BRIDGE_RX    512U /**< Receive buffer. */
#define EXAMPLE_BRIDGE_SB    64U  /**< Subnegotiation buffer (COM-PORT's longest is 6). */
#define EXAMPLE_BRIDGE_SLOTS 8U   /**< Option table: the server's 5, BINARY and COM-PORT. */

/** @brief Write data the client sent to the serial port (it may block briefly). */
typedef void (*example_serial_write_fn)(void *ctx, const uint8_t *buf, size_t len);

/** @brief One bridge session. */
typedef struct {
  otelnet_server_t srv;                       /**< The connection (core functions: &srv.t). */
  uint8_t rx[EXAMPLE_BRIDGE_RX];              /**< Its receive buffer. */
  uint8_t sb[EXAMPLE_BRIDGE_SB];              /**< Its subnegotiation buffer. */
  otelnet_slot_t slots[EXAMPLE_BRIDGE_SLOTS]; /**< Its option table. */
  example_log_t log;                          /**< Its event log. */
  otelnet_comport_t comport_state;            /**< COM-PORT's state. */
  example_comport_t comport;                  /**< The serial port it drives. */
  example_serial_write_fn serial_write;       /**< Where the client's data goes. */
  void *serial_ctx;                           /**< Its context. */
  bool dropped;                               /**< Data came before the client's BINARY. */
  bool over;                                  /**< A send to the client failed. */
  bool told;                                  /**< The kind of client was logged. */
  uint32_t to_serial;                         /**< Bytes the client sent to the serial port. */
  uint32_t from_serial;                       /**< Bytes the serial port sent to the client. */
} example_bridge_t;

/**
 * @brief Print how to reach the bridge, once it listens: the address and port for a plain
 *        Telnet client (PuTTY) and for an RFC 2217 client (pyserial), the serial port's pins
 *        and settings, and the loopback test.
 *
 * @param[in] print     The console.
 * @param[in] ctx       Its context.
 * @param[in] address   The board's address ("192.168.100.24").
 * @param[in] port      The port it listens on.
 * @param[in] wiring    The serial port's pins, as the board names them
 *                      ("uart1 TX GP4 (pin 6), RX GP5 (pin 7)").
 * @param[in] settings  The serial port's settings now.
 */
void example_bridge_banner(example_print_fn print, void *ctx, const char *address, uint16_t port,
                           const char *wiring, const example_port_settings_t *settings);

/**
 * @brief Start a bridge session on a new connection.
 *
 * @param[out] b          The session.
 * @param[in]  io         The port's I/O for the connection.
 * @param[in]  port       The serial port (applies the client's settings).
 * @param[in]  initial    Its settings now.
 * @param[in]  signature  Our SIGNATURE text.
 * @param[in]  write      Where the client's data goes.
 * @param[in]  write_ctx  Its context.
 * @param[in]  print      The console the events are logged on.
 * @param[in]  now_ms     The clock.
 * @return @c OTELNET_OK, or @c OTELNET_ERR when the connection failed at once.
 */
int8_t example_bridge_start(example_bridge_t *b, const otelnet_io_t *io,
                            const example_port_t *port, const example_port_settings_t *initial,
                            const char *signature, example_serial_write_fn write, void *write_ctx,
                            example_print_fn print, example_now_fn now_ms);

/**
 * @brief Take what the client sent: commands and settings are applied, data goes to the serial
 *        port; call it whenever input may be waiting.
 * @return @c OTELNET_OK while the session goes on, @c OTELNET_ERR when the client has gone.
 */
int8_t example_bridge_poll(example_bridge_t *b);

/** @brief Whether data from the serial port may go to the client now (read the UART only then). */
bool example_bridge_wants_serial(const example_bridge_t *b);

/**
 * @brief Send data the serial port received to the client (when example_bridge_wants_serial()).
 * @return @c OTELNET_OK, or @c OTELNET_ERR when the send failed (the session is over).
 */
int8_t example_bridge_from_serial(example_bridge_t *b, const uint8_t *buf, size_t len);

/** @brief Report line state bits (@c OTELNET_CPC_LINESTATE_*) the client's mask asks for. */
void example_bridge_linestate(example_bridge_t *b, uint8_t state);

/** @brief The session is over: log what passed each way ("Client gone: 12 bytes to the
 *         serial port, 340 from it"). */
void example_bridge_end(example_bridge_t *b);

#ifdef __cplusplus
}
#endif

#endif /* EXAMPLE_BRIDGE_H */
