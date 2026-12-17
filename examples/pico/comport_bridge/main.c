/**
 * @file main.c
 * @brief OpenTelnet example on the Pico W / Pico 2 W: a COM-PORT bridge. An RFC 2217 access
 *        server that drives uart1 (TX GP4, RX GP5): a client (pyserial's rfc2217://, the
 *        example clients with -c, ...) sets its speed and format, and reads and writes the
 *        serial line over the network. One session at a time (otelnet_pico_server_t).
 *
 * A setting the UART can't take (1.5 stop bits, mark or space parity, XON/XOFF, hardware flow
 * control and RTS/DTR without their pins, which this example doesn't wire) is answered with
 * the one it keeps. A speed is kept and answered as the client gave it, as RFC 2217 clients
 * (pyserial) expect their value back, while the UART runs at the nearest speed its divisor
 * makes (115207 for 115200 on the RP2040); one it can't come within 2% of is refused. The
 * UART is reconfigured only when a value changes. Framing, parity, break and overrun errors are
 * reported to the client (NOTIFY-LINESTATE, as its mask asks). Copy wifi_credentials.example.h
 * to wifi_credentials.h and set your network; then connect to rfc2217://<address>:2217, or
 * with a plain Telnet client (PuTTY: Telnet, port 2217) at the UART's current settings.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>

#include "example_bridge.h"
#include "example_pico.h"
#include "hardware/gpio.h"
#include "hardware/uart.h"
#include "otelnet_pico_w.h"
#include "pico/cyw43_arch.h"

#define BRIDGE_UART    uart1
#define BRIDGE_TX_PIN  4U
#define BRIDGE_RX_PIN  5U
#define BRIDGE_PORT    2217U /* RFC 2217's usual port */
#define BRIDGE_WIRING  "uart1 TX GP4 (pin 6), RX GP5 (pin 7)"

/* The LED: off while joining, on once the bridge listens, off for a moment with traffic. */
#define LED_BLINK_MS 50U

/* The most a speed the UART makes may differ from the one asked for, in percent (a UART
 * tolerates about 3% between its two ends). */
#define BAUD_TOLERANCE_PERCENT 2U

/* The data register's error bits, which come with each character (RP2040 / RP2350 UART). */
#define UART_DR_FE 0x100U /* framing */
#define UART_DR_PE 0x200U /* parity */
#define UART_DR_BE 0x400U /* break */
#define UART_DR_OE 0x800U /* overrun */

static uint8_t s_ring[TCP_WND];
static otelnet_pico_conn_t s_conn;
static otelnet_pico_server_t s_server;
static example_bridge_t s_bridge;

/** @brief The settings the UART runs with now. */
static example_port_settings_t s_applied;

/** @brief What a client gets when another one has the session. */
static const char s_busy[] = "Busy: another client has the serial port\r\n";

/** @brief The LED's state, and the traffic it last saw. */
static bool s_led_on;
static uint32_t s_led_dark_ms;
static uint32_t s_led_bytes;

/** @brief Light the LED, or not. */
static void led_set(bool on) {
  cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, on);
  s_led_on = on;
}

/** @brief On a pass of the main loop: off for a moment when data has passed, then on again. */
static void led_update(void) {
  uint32_t bytes = s_bridge.to_serial + s_bridge.from_serial;
  uint32_t now = example_pico_now_ms();

  if (bytes != s_led_bytes) {
    s_led_bytes = bytes;
    if (s_led_on) {
      led_set(false);
      s_led_dark_ms = now;
    }
  } else if (!s_led_on && (uint32_t)(now - s_led_dark_ms) >= LED_BLINK_MS) {
    led_set(true);
  } else {
    /* As it is. */
  }
}

/** @brief Apply the client's settings to the UART; false for what it can't take. */
static bool uart_apply(void *ctx, const example_port_settings_t *want) {
  bool ok = (want->baud >= 300U) && (want->baud <= 921600U) && (want->datasize >= 5U) &&
            (want->datasize <= 8U) && (want->stopsize != OTELNET_CPC_STOPSIZE_1_5) &&
            (want->parity == OTELNET_CPC_PARITY_NONE || want->parity == OTELNET_CPC_PARITY_ODD ||
             want->parity == OTELNET_CPC_PARITY_EVEN) &&
            (want->flow == OTELNET_CPC_CONTROL_FLOW_NONE) && (want->dtr == s_applied.dtr) &&
            (want->rts == s_applied.rts);

  (void)ctx;
  if (ok && want->baud != s_applied.baud) {
    /* The UART makes the nearest speed its divisor allows; the speed asked for is kept,
     * unless that one is too far from it (then the old speed comes back). */
    uint32_t made = uart_set_baudrate(BRIDGE_UART, want->baud);
    uint32_t off = (made > want->baud) ? (made - want->baud) : (want->baud - made);

    if ((uint64_t)off * 100U > (uint64_t)want->baud * BAUD_TOLERANCE_PERCENT) {
      (void)uart_set_baudrate(BRIDGE_UART, s_applied.baud);
      ok = false;
    }
  }
  if (ok) {
    uart_set_format(BRIDGE_UART, want->datasize, (want->stopsize == OTELNET_CPC_STOPSIZE_2) ? 2U : 1U,
                    (want->parity == OTELNET_CPC_PARITY_ODD)    ? UART_PARITY_ODD
                    : (want->parity == OTELNET_CPC_PARITY_EVEN) ? UART_PARITY_EVEN
                                                                : UART_PARITY_NONE);
    uart_set_break(BRIDGE_UART, want->brk);
    s_applied = *want;
  }

  return ok;
}

/** @brief PURGE-DATA: what the UART received is dropped (what it is sending can't be). */
static void uart_purge(void *ctx, uint8_t which) {
  (void)ctx;
  if (which == 1U || which == 3U) {
    while (uart_is_readable(BRIDGE_UART)) {
      (void)uart_get_hw(BRIDGE_UART)->dr;
    }
  }
}

static void uart_write(void *ctx, const uint8_t *buf, size_t len) {
  (void)ctx;
  uart_write_blocking(BRIDGE_UART, buf, len);
}

/** @brief Pass what the UART received to the client, with its line errors. */
static bool uart_pump(void) {
  bool ok = true;

  if (example_bridge_wants_serial(&s_bridge) && uart_is_readable(BRIDGE_UART)) {
    uint8_t buf[64];
    size_t n = 0U;
    uint8_t errors = 0U;

    while (n < sizeof(buf) && uart_is_readable(BRIDGE_UART)) {
      uint32_t dr = uart_get_hw(BRIDGE_UART)->dr;

      errors |= ((dr & UART_DR_FE) != 0U) ? OTELNET_CPC_LINESTATE_FRAMING : 0U;
      errors |= ((dr & UART_DR_PE) != 0U) ? OTELNET_CPC_LINESTATE_PARITY : 0U;
      errors |= ((dr & UART_DR_BE) != 0U) ? OTELNET_CPC_LINESTATE_BREAK : 0U;
      errors |= ((dr & UART_DR_OE) != 0U) ? OTELNET_CPC_LINESTATE_OVERRUN : 0U;
      buf[n] = (uint8_t)(dr & 0xFFU);
      n++;
    }
    if (errors != 0U) {
      example_bridge_linestate(&s_bridge, errors);
    }
    ok = (example_bridge_from_serial(&s_bridge, buf, n) == OTELNET_OK);
  }

  return ok;
}

int main(void) {
  int rc = 1; /* main() returns only when the bridge could not start */

  s_applied = example_comport_defaults();
  (void)uart_init(BRIDGE_UART, s_applied.baud); /* the nearest speed it makes; 115200 is kept */
  gpio_set_function(BRIDGE_TX_PIN, GPIO_FUNC_UART);
  gpio_set_function(BRIDGE_RX_PIN, GPIO_FUNC_UART);
  if (!example_pico_wifi_join()) {
    printf("Could not join the WiFi network\n");
  } else {
    otelnet_pico_init(&s_conn, s_ring, sizeof(s_ring));
    if (otelnet_pico_server_start(&s_server, BRIDGE_PORT, &s_conn) != OTELNET_OK) {
      printf("Could not listen on port %u\n", (unsigned)BRIDGE_PORT);
    } else {
      bool session = false;
      char address[48];

      otelnet_pico_server_set_busy(&s_server, (const uint8_t *)s_busy, sizeof(s_busy) - 1U);
      if (!example_pico_address(address, sizeof(address))) {
        (void)snprintf(address, sizeof(address), "<the board's address>");
      }
      example_bridge_banner(example_pico_print, NULL, address, BRIDGE_PORT, BRIDGE_WIRING,
                            &s_applied);
      led_set(true);
      for (;;) {
        int32_t ev;

        OTELNET_PICO_POLL(); /* lwIP's work, when the main loop runs it */
        ev = otelnet_pico_server_poll(&s_server);

        if (ev == OTELNET_PICO_CONNECTED) {
          example_port_t port;
          otelnet_io_t io;

          if (otelnet_pico_peer_address(&s_conn, address, sizeof(address))) {
            printf("Client %s connected\n", address);
          } else {
            printf("Client connected\n");
          }
          port.apply = uart_apply;
          port.purge = uart_purge;
          port.ctx = NULL;
          otelnet_pico_attach(&s_conn, &s_bridge.srv.t, &io);
          session = (example_bridge_start(&s_bridge, &io, &port, &s_applied,
                                          "OpenTelnet Pico W bridge", uart_write, NULL,
                                          example_pico_print, example_pico_now_ms) == OTELNET_OK);
          if (!session) {
            otelnet_pico_close(&s_conn);
          }
        } else if (ev == OTELNET_PICO_REFUSED) {
          printf("A client was turned away, told the serial port is busy\n");
        } else {
          /* Nothing new. */
        }
        if (session && (example_bridge_poll(&s_bridge) != OTELNET_OK || !uart_pump())) {
          otelnet_pico_close(&s_conn);
          session = false;
          example_bridge_end(&s_bridge);
        }
        led_update();
      }
    }
    cyw43_arch_deinit();
  }

  return rc;
}
