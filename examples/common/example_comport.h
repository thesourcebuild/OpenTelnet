/**
 * @file example_comport.h
 * @brief The examples' COM-PORT access server (RFC 2217): each request of the client is
 *        applied to a serial port and answered with the setting the port now uses.
 *
 * The port is reconfigured only when a value actually changes, so a flood of the same
 * request doesn't re-initialise it over and over; a value the port can't take is answered
 * with the setting it keeps. The example servers use a port that only remembers its
 * settings (@c example_comport_memory()); the bridges drive a real UART.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef EXAMPLE_COMPORT_H
#define EXAMPLE_COMPORT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "otelnet.h"

/** @brief A serial port's settings, as RFC 2217 values. */
typedef struct {
  uint32_t baud;    /**< Bits per second. */
  uint8_t datasize; /**< 5..8. */
  uint8_t parity;   /**< @c OTELNET_CPC_PARITY_*. */
  uint8_t stopsize; /**< @c OTELNET_CPC_STOPSIZE_*. */
  uint8_t flow;     /**< @c OTELNET_CPC_CONTROL_FLOW_NONE, @c _XONXOFF or @c _HARDWARE. */
  bool dtr;         /**< DTR on. */
  bool rts;         /**< RTS on. */
  bool brk;         /**< Sending a break. */
} example_port_settings_t;

/** @brief A serial port. */
typedef struct {
  /** Apply @p want (called only when something changed). false: the port can't, and keeps
   *  its settings. */
  bool (*apply)(void *ctx, const example_port_settings_t *want);
  /** Purge the port's buffers: 1 what it received, 2 what it is to send, 3 both. NULL: none. */
  void (*purge)(void *ctx, uint8_t which);
  void *ctx; /**< The port's context. */
} example_port_t;

/** @brief The access server's side of one connection. */
typedef struct {
  example_port_t port;          /**< The port. */
  example_port_settings_t now;  /**< Its settings now. */
  const char *signature;        /**< Our SIGNATURE text. */
  bool suspended;               /**< The client asked us to stop sending (FLOWCONTROL-SUSPEND). */
} example_comport_t;

/** @brief Start with @p port at @p initial; @p signature answers the client's SIGNATURE. */
void example_comport_init(example_comport_t *cp, const example_port_t *port,
                          const example_port_settings_t *initial, const char *signature);

/** @brief Apply an @c OTELNET_EV_COMPORT event and answer it (from the connection's handler). */
void example_comport_event(example_comport_t *cp, otelnet_t *t, const otelnet_event_t *ev);

/** @brief A port that takes any setting and only remembers it (the example servers'). */
example_port_t example_comport_memory(void);

/** @brief 115200 8N1, no flow control, DTR and RTS on. */
example_port_settings_t example_comport_defaults(void);

/**
 * @brief @p s in words: speed, data bits, parity and stop bits, and the flow control when
 *        there is one ("115200 8N1", "9600 7E2, XON/XOFF"), in @p text (@p size bytes,
 *        NUL-terminated).
 */
void example_comport_describe(const example_port_settings_t *s, char *text, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* EXAMPLE_COMPORT_H */
