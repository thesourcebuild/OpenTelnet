/**
 * @file example_bridge.c
 * @brief The COM-PORT bridges' session (see example_bridge.h).
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "example_bridge.h"

static void bridge_on_event(otelnet_t *t, const otelnet_event_t *ev, void *ctx);
static void bridge_tell_kind(example_bridge_t *b);
static void bridge_tell_changes(example_bridge_t *b, const example_port_settings_t *was);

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
        bridge_tell_kind(b);
        b->serial_write(b->serial_ctx, buf, (size_t)n);
        b->to_serial += (uint32_t)n;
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
    bridge_tell_kind(b);
    if (otelnet_write(&b->srv.t, buf, len) >= 0 && otelnet_flush(&b->srv.t) == OTELNET_OK) {
      b->from_serial += (uint32_t)len;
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

void example_bridge_end(example_bridge_t *b) {
  if (b != NULL) {
    char line[96];

    (void)snprintf(line, sizeof(line), "Client gone: %lu bytes to the serial port, %lu from it",
                   (unsigned long)b->to_serial, (unsigned long)b->from_serial);
    example_log_line(&b->log, line);
  }
}

void example_bridge_banner(example_print_fn print, void *ctx, const char *address, uint16_t port,
                           const char *wiring, const example_port_settings_t *settings) {
  if (print != NULL && address != NULL && wiring != NULL && settings != NULL) {
    char line[160];
    char now[48];

    example_comport_describe(settings, now, sizeof(now));
    (void)snprintf(line, sizeof(line), "OpenTelnet COM-PORT bridge on %s port %u", address,
                   (unsigned)port);
    print(ctx, line);
    (void)snprintf(line, sizeof(line), "  PuTTY or telnet: Telnet to %s, port %u", address,
                   (unsigned)port);
    print(ctx, line);
    (void)snprintf(line, sizeof(line), "  RFC 2217 client: rfc2217://%s:%u (pyserial)", address,
                   (unsigned)port);
    print(ctx, line);
    (void)snprintf(line, sizeof(line), "  Serial port: %s, %s", wiring, now);
    print(ctx, line);
    print(ctx, "  Loopback test: join TX and RX, and what you type comes back");
  }
}

/** @brief Log, once, a plain Telnet client: data passes, and COM-PORT isn't on. */
static void bridge_tell_kind(example_bridge_t *b) {
  if (!b->told && !otelnet_remote_enabled(&b->srv.t, OTELNET_OPT_COM_PORT)) {
    char line[96];
    char now[48];

    b->told = true;
    example_comport_describe(&b->comport.now, now, sizeof(now));
    (void)snprintf(line, sizeof(line), "Plain Telnet client: the serial port stays at %s", now);
    example_log_line(&b->log, line);
  }
}

/** @brief Log the settings the client changed, in words. */
static void bridge_tell_changes(example_bridge_t *b, const example_port_settings_t *was) {
  const example_port_settings_t *now = &b->comport.now;
  char line[80];

  if (now->baud != was->baud || now->datasize != was->datasize || now->parity != was->parity ||
      now->stopsize != was->stopsize || now->flow != was->flow) {
    char text[48];

    example_comport_describe(now, text, sizeof(text));
    (void)snprintf(line, sizeof(line), "Serial port now %s", text);
    example_log_line(&b->log, line);
  }
  if (now->dtr != was->dtr) {
    example_log_line(&b->log, now->dtr ? "DTR on" : "DTR off");
  }
  if (now->rts != was->rts) {
    example_log_line(&b->log, now->rts ? "RTS on" : "RTS off");
  }
  if (now->brk != was->brk) {
    example_log_line(&b->log, now->brk ? "Break on" : "Break off");
  }
}

/** @brief Every event is logged; COM-PORT's go to the serial port, and what they change is
 *         told; COM-PORT turning on tells an RFC 2217 client. */
static void bridge_on_event(otelnet_t *t, const otelnet_event_t *ev, void *ctx) {
  example_bridge_t *b = (example_bridge_t *)ctx;

  example_log_event(&b->log, ev);
  if (ev->type == OTELNET_EV_COMPORT) {
    example_port_settings_t was = b->comport.now;

    example_comport_event(&b->comport, t, ev);
    bridge_tell_changes(b, &was);
  } else if (ev->type == OTELNET_EV_OPTION && ev->option.code == OTELNET_OPT_COM_PORT &&
             !ev->option.local && ev->option.on) {
    b->told = true;
    example_log_line(&b->log, "RFC 2217 client: it sets the serial port");
  } else {
    /* Logged only. */
  }
}
