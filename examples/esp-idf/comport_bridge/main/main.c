/**
 * @file main.c
 * @brief OpenTelnet example on ESP-IDF: a COM-PORT bridge. An RFC 2217 access server that
 *        drives the board's UART (bridge_config.h): a client (pyserial's rfc2217://, the
 *        example clients with -c, ...) sets its speed and format, and reads and writes the
 *        serial line over the network. One client at a time; others are turned away.
 *
 * A setting the UART can't take (mark or space parity; hardware flow control or RTS without
 * the pins; DTR, which this example doesn't wire) is answered with the one it keeps. The UART
 * is reconfigured only when a value changes. Its framing, parity, break and overrun errors
 * are reported to the client (NOTIFY-LINESTATE, as its mask asks). Copy
 * main/wifi_credentials.example.h to main/wifi_credentials.h and set your network, then:
 * idf.py build flash monitor, and connect to rfc2217://<the board's address>:2217, or with a
 * plain Telnet client (PuTTY: Telnet, port 2217) at the UART's current settings.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>

#include <arpa/inet.h>
#include <sys/socket.h>

#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#include "bridge_config.h"
#include "example_bridge.h"
#include "example_idf.h"
#include "otelnet_socket.h"

/** @brief How long the loop waits on the client before it looks at the UART again. */
#define POLL_MS 5U

#define UART_BUFFER 1024
#define UART_EVENTS 16

/** @brief The session: kept off the task's stack. */
static example_bridge_t s_bridge;

/** @brief The UART's event queue (line errors). */
static QueueHandle_t s_uart_events;

/** @brief The settings the UART runs with now. */
static example_port_settings_t s_applied;

/** @brief What a client gets when another one has the session. */
static const char s_busy[] = "Busy: another client has the serial port\r\n";

/** @brief The address of @p conn's peer, in @p text; false when it has none. */
static bool peer_address(const otelnet_socket_conn_t *conn, char *text, size_t size) {
  struct sockaddr_storage addr;
  socklen_t len = (socklen_t)sizeof(addr);
  bool found = false;

  if (getpeername(conn->fd, (struct sockaddr *)&addr, &len) == 0) {
    if (addr.ss_family == AF_INET) {
      found = (inet_ntop(AF_INET, &((struct sockaddr_in *)&addr)->sin_addr, text,
                         (socklen_t)size) != NULL);
    } else if (addr.ss_family == AF_INET6) {
      found = (inet_ntop(AF_INET6, &((struct sockaddr_in6 *)&addr)->sin6_addr, text,
                         (socklen_t)size) != NULL);
    } else {
      /* Another family: no address to show. */
    }
  }

  return found;
}

/** @brief Turn away the clients waiting while a session runs: each gets s_busy, then its
 *         connection closes. */
static void turn_away_waiting(otelnet_socket_conn_t *listener) {
  otelnet_socket_conn_t extra;

  otelnet_socket_init(&extra);
  while (otelnet_socket_accept(listener, 0U, &extra) == 1) {
    otelnet_io_t io;
    char address[48];

    /* No protocol on it: the text goes as it is, then the connection closes */
    otelnet_socket_attach(&extra, NULL, &io);
    (void)io.send(io.ctx, (const uint8_t *)s_busy, sizeof(s_busy) - 1U);
    if (peer_address(&extra, address, sizeof(address))) {
      printf("Client %s turned away, told the serial port is busy\n", address);
    } else {
      printf("A client was turned away, told the serial port is busy\n");
    }
    otelnet_socket_close(&extra);
  }
}

/** @brief Apply the client's settings to the UART; false for what it can't take. */
static bool uart_apply(void *ctx, const example_port_settings_t *want) {
  static const uart_word_length_t sizes[] = {UART_DATA_5_BITS, UART_DATA_6_BITS, UART_DATA_7_BITS,
                                             UART_DATA_8_BITS};
  bool has_flow_pins = (BRIDGE_RTS_PIN >= 0) && (BRIDGE_CTS_PIN >= 0);
  bool ok = (want->baud >= 300U) && (want->baud <= 5000000U) && (want->datasize >= 5U) &&
            (want->datasize <= 8U) &&
            (want->parity == OTELNET_CPC_PARITY_NONE || want->parity == OTELNET_CPC_PARITY_ODD ||
             want->parity == OTELNET_CPC_PARITY_EVEN) &&
            (want->flow != OTELNET_CPC_CONTROL_FLOW_HARDWARE || has_flow_pins) &&
            (want->rts == s_applied.rts || (BRIDGE_RTS_PIN >= 0 &&
                                            want->flow != OTELNET_CPC_CONTROL_FLOW_HARDWARE)) &&
            (want->dtr == s_applied.dtr);

  (void)ctx;
  if (ok) {
    uart_port_t u = BRIDGE_UART;

    (void)uart_set_baudrate(u, want->baud);
    (void)uart_set_word_length(u, sizes[want->datasize - 5U]);
    (void)uart_set_parity(u, (want->parity == OTELNET_CPC_PARITY_ODD)    ? UART_PARITY_ODD
                             : (want->parity == OTELNET_CPC_PARITY_EVEN) ? UART_PARITY_EVEN
                                                                         : UART_PARITY_DISABLE);
    (void)uart_set_stop_bits(u, (want->stopsize == OTELNET_CPC_STOPSIZE_2)     ? UART_STOP_BITS_2
                                : (want->stopsize == OTELNET_CPC_STOPSIZE_1_5) ? UART_STOP_BITS_1_5
                                                                               : UART_STOP_BITS_1);
    (void)uart_set_hw_flow_ctrl(u,
                                (want->flow == OTELNET_CPC_CONTROL_FLOW_HARDWARE)
                                    ? UART_HW_FLOWCTRL_CTS_RTS
                                    : UART_HW_FLOWCTRL_DISABLE,
                                100);
    (void)uart_set_sw_flow_ctrl(u, want->flow == OTELNET_CPC_CONTROL_FLOW_XONXOFF, 20, 100);
    if (BRIDGE_RTS_PIN >= 0 && want->flow != OTELNET_CPC_CONTROL_FLOW_HARDWARE) {
      (void)uart_set_rts(u, want->rts ? 0 : 1); /* RTS is active low */
    }
    /* A break holds the line low: the TX signal inverted. */
    (void)uart_set_line_inverse(u, want->brk ? UART_SIGNAL_TXD_INV : UART_SIGNAL_INV_DISABLE);
    s_applied = *want;
  }

  return ok;
}

/** @brief PURGE-DATA: what the UART received is dropped (what it is sending can't be). */
static void uart_purge(void *ctx, uint8_t which) {
  (void)ctx;
  if (which == 1U || which == 3U) {
    (void)uart_flush_input(BRIDGE_UART);
  }
}

static void uart_write(void *ctx, const uint8_t *buf, size_t len) {
  (void)ctx;
  (void)uart_write_bytes(BRIDGE_UART, buf, len);
}

/** @brief The UART's line errors since the last call, as NOTIFY-LINESTATE bits. */
static uint8_t uart_line_errors(void) {
  uart_event_t event;
  uint8_t state = 0U;

  while (xQueueReceive(s_uart_events, &event, 0) == pdTRUE) {
    if (event.type == UART_FRAME_ERR) {
      state |= OTELNET_CPC_LINESTATE_FRAMING;
    } else if (event.type == UART_PARITY_ERR) {
      state |= OTELNET_CPC_LINESTATE_PARITY;
    } else if (event.type == UART_BREAK) {
      state |= OTELNET_CPC_LINESTATE_BREAK;
    } else if (event.type == UART_FIFO_OVF || event.type == UART_BUFFER_FULL) {
      state |= OTELNET_CPC_LINESTATE_OVERRUN;
    } else {
      /* Data, and the events not reported. */
    }
  }

  return state;
}

/** @brief One client's session, until it goes. */
static void bridge_serve(otelnet_socket_conn_t *listener, otelnet_socket_conn_t *conn) {
  example_port_t port;
  otelnet_io_t io;

  port.apply = uart_apply;
  port.purge = uart_purge;
  port.ctx = NULL;
  otelnet_socket_attach(conn, &s_bridge.srv.t, &io);
  if (example_bridge_start(&s_bridge, &io, &port, &s_applied, "OpenTelnet ESP-IDF bridge",
                           uart_write, NULL, example_idf_print, example_idf_now_ms) == OTELNET_OK) {
    bool on = true;

    while (on && otelnet_socket_wait(conn, POLL_MS) >= 0) {
      uint8_t errors = uart_line_errors();
      size_t waiting = 0U;

      on = (example_bridge_poll(&s_bridge) == OTELNET_OK);
      if (on && errors != 0U) {
        example_bridge_linestate(&s_bridge, errors);
      }
      if (on && example_bridge_wants_serial(&s_bridge) &&
          uart_get_buffered_data_len(BRIDGE_UART, &waiting) == ESP_OK && waiting > 0U) {
        uint8_t buf[128];
        int n = uart_read_bytes(BRIDGE_UART, buf, (waiting < sizeof(buf)) ? waiting : sizeof(buf), 0);

        on = (n <= 0) || (example_bridge_from_serial(&s_bridge, buf, (size_t)n) == OTELNET_OK);
      }
      turn_away_waiting(listener);
    }
  }
}

void app_main(void) {
  otelnet_socket_conn_t listener;
  uart_config_t uart = {
      .baud_rate = 0, /* the defaults' speed, below */
      .data_bits = UART_DATA_8_BITS,
      .parity = UART_PARITY_DISABLE,
      .stop_bits = UART_STOP_BITS_1,
      .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
      .rx_flow_ctrl_thresh = 100,
      .source_clk = UART_SCLK_DEFAULT,
  };

  /* 8N1 at the speed of example_comport_defaults(), which the bridge reports */
  s_applied = example_comport_defaults();
  uart.baud_rate = (int)s_applied.baud;
  ESP_ERROR_CHECK(uart_driver_install(BRIDGE_UART, UART_BUFFER, UART_BUFFER, UART_EVENTS,
                                      &s_uart_events, 0));
  ESP_ERROR_CHECK(uart_param_config(BRIDGE_UART, &uart));
  ESP_ERROR_CHECK(uart_set_pin(BRIDGE_UART, BRIDGE_TX_PIN, BRIDGE_RX_PIN, BRIDGE_RTS_PIN,
                               BRIDGE_CTS_PIN));
  if (!example_idf_wifi_join()) {
    printf("Could not join the WiFi network\n");
  } else if (otelnet_socket_listen(&listener, BRIDGE_PORT, 1) != OTELNET_OK) {
    printf("Could not listen on port %u\n", (unsigned)BRIDGE_PORT);
  } else {
    char address[48];
    char wiring[48];

    if (!example_idf_address(address, sizeof(address))) {
      (void)snprintf(address, sizeof(address), "<the board's address>");
    }
    (void)snprintf(wiring, sizeof(wiring), "UART%d TX GPIO%d, RX GPIO%d", (int)BRIDGE_UART,
                   (int)BRIDGE_TX_PIN, (int)BRIDGE_RX_PIN);
    example_bridge_banner(example_idf_print, NULL, address, BRIDGE_PORT, wiring, &s_applied);
    for (;;) {
      otelnet_socket_conn_t conn;

      if (otelnet_socket_accept(&listener, 1000U, &conn) == 1) {
        if (peer_address(&conn, address, sizeof(address))) {
          printf("Client %s connected\n", address);
        } else {
          printf("Client connected\n");
        }
        bridge_serve(&listener, &conn);
        otelnet_socket_close(&conn);
        example_bridge_end(&s_bridge);
      }
    }
  }
}
