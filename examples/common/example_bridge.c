/**
 * @file example_bridge.c
 * @brief The COM-PORT bridges' session (see example_bridge.h).
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <string.h>

#include "example_bridge.h"

static void bridge_on_event(otelnet_t *t, const otelnet_event_t *ev, void *ctx);

int8_t example_bridge_start(example_bridge_t *b, const otelnet_io_t *io,
                            const example_port_t *port, const example_port_settings_t *initial,
                            const char *signature, example_serial_write_fn write, void *write_ctx,
                            example_print_fn print, example_now_fn now_ms) {
  int8_t rc = OTELNET_ERR;

  if (b != NULL && io != NULL && port != NULL && initial != NULL && write != NULL &&
      print != NULL && now_ms != NULL) {
    otelnet_mem_t mem;

    (void)memset(b, 0, sizeof(*b));
    mem.rx = b->rx;
    mem.rx_size = sizeof(b->rx);
    mem.sb = b->sb;
    mem.sb_size = sizeof(b->sb);
    mem.slots = b->slots;
    mem.slot_count = EXAMPLE_BRIDGE_SLOTS;
    example_log_init(&b->log, print, NULL, now_ms, NULL);
    example_comport_init(&b->comport, port, initial, signature);
    b->serial_write = write;
    b->serial_ctx = write_ctx;
    if (otelnet_server_init(&b->srv, io, &mem) == OTELNET_OK) {
      otelnet_t *t = &b->srv.t;
      bool ok = (otelnet_use(t, &otelnet_opt_binary, NULL,
                             (uint8_t)(OTELNET_POLICY_LOCAL | OTELNET_POLICY_REMOTE)) ==
                 OTELNET_OK) &&
                (otelnet_use(t, &otelnet_opt_comport, &b->comport_state, OTELNET_POLICY_REMOTE) ==
                 OTELNET_OK);

      otelnet_set_handler(t, bridge_on_event, b);
      /* WILL ECHO and WILL SGA: a plain Telnet client in character mode, the device echoing.
       * BINARY both ways, asked for now: serial data passes only in BINARY, and a plain Telnet
       * client (PuTTY, telnet) agrees to it but never asks for it. COM-PORT, which asks for
       * it too, waits for the client's WILL (RFC 2217). */
      ok = ok && (otelnet_server_negotiate(&b->srv) == OTELNET_OK) &&
           (otelnet_request_local(t, OTELNET_OPT_BINARY, true) == OTELNET_OK) &&
           (otelnet_request_remote(t, OTELNET_OPT_BINARY, true) == OTELNET_OK);
      rc = ok ? OTELNET_OK : OTELNET_ERR;
    }
  }

  return rc;
}

int8_t example_bridge_poll(example_bridge_t *b) {
  int8_t rc = OTELNET_ERR;

  if (b != NULL && !b->over) {
    otelnet_t *t = &b->srv.t;
    uint8_t buf[128];
    int32_t n;

    example_log_poll(&b->log);
    do {
      n = otelnet_read_into(t, buf, sizeof(buf));
      if (n > 0 && otelnet_remote_enabled(t, OTELNET_OPT_BINARY)) {
        b->serial_write(b->serial_ctx, buf, (size_t)n);
      } else if (n > 0 && !b->dropped) {
        /* Without BINARY the NVT rules have changed the data: it isn't passed on. */
        b->dropped = true;
        example_log_line(&b->log, "data before the client's BINARY dropped");
      } else {
        /* Nothing, or dropped again. */
      }
    } while (n > 0 || (n == 0 && otelnet_pending(t)));
    rc = (n >= 0 && !b->over) ? OTELNET_OK : OTELNET_ERR;
  }

  return rc;
}

bool example_bridge_wants_serial(const example_bridge_t *b) {
  return (b != NULL) && !b->over && !b->comport.suspended &&
         otelnet_local_enabled(&b->srv.t, OTELNET_OPT_BINARY);
}

int8_t example_bridge_from_serial(example_bridge_t *b, const uint8_t *buf, size_t len) {
  int8_t rc = OTELNET_ERR;

  if (b != NULL && !b->over) {
    if (otelnet_write(&b->srv.t, buf, len) >= 0 && otelnet_flush(&b->srv.t) == OTELNET_OK) {
      rc = OTELNET_OK;
    } else {
      b->over = true; /* the client stopped reading, or is gone */
    }
  }

  return rc;
}

void example_bridge_linestate(example_bridge_t *b, uint8_t state) {
  if (b != NULL && !b->over) {
    (void)otelnet_comport_notify(&b->srv.t, OTELNET_CPC_NOTIFY_LINESTATE, state);
  }
}

/** @brief Every event is logged; COM-PORT's go to the serial port. */
static void bridge_on_event(otelnet_t *t, const otelnet_event_t *ev, void *ctx) {
  example_bridge_t *b = (example_bridge_t *)ctx;

  example_log_event(&b->log, ev);
  if (ev->type == OTELNET_EV_COMPORT) {
    example_comport_event(&b->comport, t, ev);
  }
}
