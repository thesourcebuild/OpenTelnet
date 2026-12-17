/**
 * @file comport_bridge.ino
 * @brief OpenTelnet example on Arduino (ESP32 core 3.0 or later, Pico W / Pico 2 W with
 *        arduino-pico, UNO R4 WiFi): a COM-PORT bridge. An RFC 2217 access server that drives
 *        Serial1: a client (pyserial's rfc2217://, the example clients with -c, ...) sets its
 *        speed and format, and reads and writes the serial line over the network. One session
 *        at a time (otelnet_arduino_server_t).
 *
 * Serial1's pins: ESP32 RX 16 / TX 17 (set below), Pico W GP1 / GP0, UNO R4 D0 / D1. The
 * serial port takes 5..8 data bits, no, even or odd parity, 1 or 2 stop bits and no flow
 * control; any other setting (mark or space parity, 1.5 stop bits, flow control, break, DTR,
 * RTS) is answered with the one it keeps. Serial1 is restarted only when a value changes.
 * Data passes in each direction once BINARY is on in that direction; the bridge asks for it
 * both ways as a session starts, so a plain Telnet client (PuTTY: Telnet, port 2217) works
 * at the serial port's current settings. Copy wifi_credentials.example.h to
 * wifi_credentials.h, next to this sketch, and set your network; then connect to
 * rfc2217://<the board's address>:2217, or with Telnet.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <otelnet_arduino.h>
#include <string.h>

/* Your network, in a file git ignores: copy wifi_credentials.example.h to wifi_credentials.h. */
#if defined(__has_include)
#if !__has_include("wifi_credentials.h")
#error "Copy wifi_credentials.example.h to wifi_credentials.h and set your network"
#endif
#endif
#include "wifi_credentials.h"

#define BRIDGE_PORT 2217 /* RFC 2217's usual port */
#define USB_WAIT_MS 3000UL
#if defined(ARDUINO_ARCH_ESP32)
#define BRIDGE_RX_PIN 16
#define BRIDGE_TX_PIN 17
#define BRIDGE_WIRING "Serial1 TX 17, RX 16"
#elif defined(ARDUINO_ARCH_RP2040)
#define BRIDGE_WIRING "Serial1 TX GP0 (pin 1), RX GP1 (pin 2)"
#else
#define BRIDGE_WIRING "Serial1 TX D1, RX D0"
#endif

/* What a client gets when another one has the session. */
static const char s_busy[] = "Busy: another client has the serial port\r\n";

static WiFiServer s_wifi_server(BRIDGE_PORT);
static otelnet_arduino_server_t s_server;
static otelnet_arduino_conn_t s_conn;
static otelnet_server_t s_srv;
static uint8_t s_rx[512];
static uint8_t s_sb[64];
static otelnet_slot_t s_slots[8];
static otelnet_comport_t s_comport;

static bool s_session;
static bool s_over;
static bool s_suspended; /* the client asked us to stop sending (FLOWCONTROL-SUSPEND) */
static bool s_dropped;   /* data came before the client's BINARY */
static bool s_told;      /* the kind of client was printed */
static uint32_t s_to_serial;   /* bytes the client sent to Serial1 */
static uint32_t s_from_serial; /* bytes Serial1 sent to the client */

/* Serial1's settings now, as RFC 2217 values. */
static uint32_t s_baud = 115200U;
static uint8_t s_datasize = 8U;
static uint8_t s_parity = OTELNET_CPC_PARITY_NONE;
static uint8_t s_stopsize = OTELNET_CPC_STOPSIZE_1;

/** Serial1's settings in words ("115200 8N1"), then the end of the line. */
static void print_settings(void) {
  Serial.print(s_baud);
  Serial.print(' ');
  Serial.print(s_datasize);
  Serial.print((s_parity == OTELNET_CPC_PARITY_ODD) ? 'O'
               : (s_parity == OTELNET_CPC_PARITY_EVEN) ? 'E' : 'N');
  Serial.println((s_stopsize == OTELNET_CPC_STOPSIZE_2) ? "2" : "1");
}

/** Print, once, a plain Telnet client: data passes, and COM-PORT isn't on. */
static void tell_kind(otelnet_t *t) {
  if (!s_told && !otelnet_remote_enabled(t, OTELNET_OPT_COM_PORT)) {
    s_told = true;
    Serial.print("Plain Telnet client: the serial port stays at ");
    print_settings();
  }
}

/** The core's SERIAL_* format for a setting, or 0 when Serial1 can't take it. */
static unsigned long serial_format(uint8_t datasize, uint8_t parity, uint8_t stopsize) {
  static const unsigned long formats[4][3][2] = {
      {{SERIAL_5N1, SERIAL_5N2}, {SERIAL_5E1, SERIAL_5E2}, {SERIAL_5O1, SERIAL_5O2}},
      {{SERIAL_6N1, SERIAL_6N2}, {SERIAL_6E1, SERIAL_6E2}, {SERIAL_6O1, SERIAL_6O2}},
      {{SERIAL_7N1, SERIAL_7N2}, {SERIAL_7E1, SERIAL_7E2}, {SERIAL_7O1, SERIAL_7O2}},
      {{SERIAL_8N1, SERIAL_8N2}, {SERIAL_8E1, SERIAL_8E2}, {SERIAL_8O1, SERIAL_8O2}},
  };
  /* RFC 2217's parity values: 1 none, 2 odd, 3 even. */
  int p = (parity == OTELNET_CPC_PARITY_NONE) ? 0 : (parity == OTELNET_CPC_PARITY_EVEN) ? 1
          : (parity == OTELNET_CPC_PARITY_ODD)  ? 2 : -1;
  bool ok = (datasize >= 5U) && (datasize <= 8U) && (p >= 0) &&
            (stopsize == OTELNET_CPC_STOPSIZE_1 || stopsize == OTELNET_CPC_STOPSIZE_2);

  return ok ? formats[datasize - 5U][p][(stopsize == OTELNET_CPC_STOPSIZE_2) ? 1 : 0] : 0UL;
}

/** Start Serial1 with a setting; false when it can't take it (the old one stays). */
static bool serial_apply(uint32_t baud, uint8_t datasize, uint8_t parity, uint8_t stopsize) {
  unsigned long format = serial_format(datasize, parity, stopsize);
  bool changed = (baud != s_baud) || (datasize != s_datasize) || (parity != s_parity) ||
                 (stopsize != s_stopsize);
  bool ok = (format != 0UL) && (baud >= 300U) && (baud <= 921600U);

  if (ok && changed) {
    Serial1.end();
#if defined(ARDUINO_ARCH_ESP32)
    Serial1.begin(baud, format, BRIDGE_RX_PIN, BRIDGE_TX_PIN);
#else
    Serial1.begin(baud, format);
#endif
    s_baud = baud;
    s_datasize = datasize;
    s_parity = parity;
    s_stopsize = stopsize;
    Serial.print("Serial port now ");
    print_settings();
  }

  return ok;
}

/** SET-CONTROL: only "no flow control", break off, DTR and RTS on: what Serial1 is. */
static uint32_t control_answer(uint8_t value) {
  uint32_t answer = OTELNET_CPC_CONTROL_FLOW_NONE;

  if (value >= OTELNET_CPC_CONTROL_BREAK_REQUEST && value <= OTELNET_CPC_CONTROL_BREAK_OFF) {
    answer = OTELNET_CPC_CONTROL_BREAK_OFF;
  } else if (value >= OTELNET_CPC_CONTROL_DTR_REQUEST && value <= OTELNET_CPC_CONTROL_DTR_OFF) {
    answer = OTELNET_CPC_CONTROL_DTR_ON;
  } else if (value >= OTELNET_CPC_CONTROL_RTS_REQUEST && value <= OTELNET_CPC_CONTROL_RTS_OFF) {
    answer = OTELNET_CPC_CONTROL_RTS_ON;
  } else if ((value >= OTELNET_CPC_CONTROL_INFLOW_REQUEST &&
              value <= OTELNET_CPC_CONTROL_INFLOW_HARDWARE) ||
             value == OTELNET_CPC_CONTROL_INFLOW_DTR) {
    answer = OTELNET_CPC_CONTROL_INFLOW_NONE;
  }

  return answer;
}

/** A COM-PORT request: applied to Serial1 and answered with the setting it now uses. */
static void comport_event(otelnet_t *t, const otelnet_event_t *ev) {
  uint32_t value = ev->comport.value;
  bool query = ev->comport.query;
  uint32_t answer = value;
  bool answers = true;

  switch (ev->comport.command) {
  case OTELNET_CPC_SET_BAUDRATE:
    if (!query) {
      (void)serial_apply(value, s_datasize, s_parity, s_stopsize);
    }
    answer = s_baud;
    break;
  case OTELNET_CPC_SET_DATASIZE:
    if (!query) {
      (void)serial_apply(s_baud, (uint8_t)value, s_parity, s_stopsize);
    }
    answer = s_datasize;
    break;
  case OTELNET_CPC_SET_PARITY:
    if (!query) {
      (void)serial_apply(s_baud, s_datasize, (uint8_t)value, s_stopsize);
    }
    answer = s_parity;
    break;
  case OTELNET_CPC_SET_STOPSIZE:
    if (!query) {
      (void)serial_apply(s_baud, s_datasize, s_parity, (uint8_t)value);
    }
    answer = s_stopsize;
    break;
  case OTELNET_CPC_SET_CONTROL:
    answer = control_answer((uint8_t)value);
    break;
  case OTELNET_CPC_PURGE_DATA:
    if (value == 1U || value == 3U) {
      while (Serial1.available() > 0) {
        (void)Serial1.read(); /* what it received; what it is sending can't be */
      }
    }
    break;
  case OTELNET_CPC_SET_LINESTATE_MASK:
  case OTELNET_CPC_SET_MODEMSTATE_MASK:
    break; /* confirmed as asked */
  case OTELNET_CPC_FLOWCONTROL_SUSPEND:
  case OTELNET_CPC_FLOWCONTROL_RESUME:
    s_suspended = (ev->comport.command == OTELNET_CPC_FLOWCONTROL_SUSPEND);
    answers = false;
    break;
  default:
    if (ev->comport.command == OTELNET_CPC_SIGNATURE && ev->comport.text.len == 0U) {
      static const char signature[] = "OpenTelnet Arduino bridge";

      (void)otelnet_comport_signature(t, (const uint8_t *)signature, sizeof(signature) - 1U);
    }
    answers = false;
    break;
  }
  if (answers) {
    (void)otelnet_comport_confirm(t, ev->comport.command, answer);
  }
}

static void on_event(otelnet_t *t, const otelnet_event_t *ev, void *ctx) {
  (void)ctx;
  if (ev->type == OTELNET_EV_COMPORT) {
    comport_event(t, ev);
  } else if (ev->type == OTELNET_EV_OPTION) {
    Serial.print(otelnet_option_name(ev->option.code));
    Serial.print(ev->option.local ? " (our side) " : " (the peer's side) ");
    Serial.println(ev->option.on ? "on" : (ev->option.refused ? "refused" : "off"));
    if (ev->option.code == OTELNET_OPT_COM_PORT && !ev->option.local && ev->option.on) {
      s_told = true;
      Serial.println("RFC 2217 client: it sets the serial port");
    }
  }
}

static bool session_start(void) {
  otelnet_t *t = &s_srv.t;
  const otelnet_mem_t mem = {s_rx, sizeof(s_rx), s_sb, sizeof(s_sb), s_slots, 8U};
  otelnet_io_t io;
  bool ok;

  s_over = false;
  s_suspended = false;
  s_dropped = false;
  s_told = false;
  s_to_serial = 0U;
  s_from_serial = 0U;
  otelnet_arduino_attach(&s_conn, t, &io);
  ok = (otelnet_server_init(&s_srv, &io, &mem) == OTELNET_OK) &&
       (otelnet_use(t, &otelnet_opt_binary, NULL,
                    (uint8_t)(OTELNET_POLICY_LOCAL | OTELNET_POLICY_REMOTE)) == OTELNET_OK) &&
       (otelnet_use(t, &otelnet_opt_comport, &s_comport, OTELNET_POLICY_REMOTE) == OTELNET_OK);
  otelnet_set_handler(t, on_event, NULL);

  /* WILL ECHO and WILL SGA: a plain Telnet client in character mode, the device echoing.
   * BINARY both ways, asked for now: serial data passes only in BINARY, and a plain Telnet
   * client (PuTTY, telnet) agrees to it but never asks for it. COM-PORT, which asks for it
   * too, waits for the client's WILL (RFC 2217). */
  return ok && (otelnet_server_negotiate(&s_srv) == OTELNET_OK) &&
         (otelnet_request_local(t, OTELNET_OPT_BINARY, true) == OTELNET_OK) &&
         (otelnet_request_remote(t, OTELNET_OPT_BINARY, true) == OTELNET_OK);
}

/** Move data both ways, each once BINARY is on in its direction. */
static void session_poll(void) {
  otelnet_t *t = &s_srv.t;
  uint8_t buf[64];
  int32_t n;

  do {
    n = otelnet_read_into(t, buf, sizeof(buf));
    if (n > 0 && otelnet_remote_enabled(t, OTELNET_OPT_BINARY)) {
      tell_kind(t);
      (void)Serial1.write(buf, (size_t)n);
      s_to_serial += (uint32_t)n;
    } else if (n > 0 && !s_dropped) {
      s_dropped = true;
      Serial.println("Data before the client's BINARY dropped");
    }
  } while (n > 0);
  s_over = (n < 0);
  if (!s_over && !s_suspended && otelnet_local_enabled(t, OTELNET_OPT_BINARY) &&
      Serial1.available() > 0) {
    size_t len = 0U;

    while (len < sizeof(buf) && Serial1.available() > 0) {
      buf[len++] = (uint8_t)Serial1.read();
    }
    tell_kind(t);
    s_over = (otelnet_write(t, buf, len) < 0);
    if (!s_over) {
      s_from_serial += (uint32_t)len;
    }
  }
}

void setup() {
  uint32_t start = (uint32_t)millis();

  Serial.begin(115200);
  while (!Serial && ((uint32_t)millis() - start) < USB_WAIT_MS) {
    /* Waiting for a serial monitor. */
  }
#if defined(ARDUINO_ARCH_ESP32)
  Serial1.begin(s_baud, SERIAL_8N1, BRIDGE_RX_PIN, BRIDGE_TX_PIN);
#else
  Serial1.begin(s_baud, SERIAL_8N1);
#endif
  Serial.println("Joining the WiFi network ...");
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  otelnet_arduino_init(&s_conn);
  otelnet_arduino_server_init(&s_server, &s_wifi_server);
  otelnet_arduino_server_set_busy(&s_server, (const uint8_t *)s_busy, sizeof(s_busy) - 1U);
}

void loop() {
  int32_t ev = OTELNET_ARDUINO_NONE;

  if (WiFi.status() == WL_CONNECTED) {
    ev = otelnet_arduino_server_poll(&s_server, &s_conn);
  }

  if (ev == OTELNET_ARDUINO_LISTENING) {
    Serial.print("OpenTelnet COM-PORT bridge on ");
    Serial.print(WiFi.localIP());
    Serial.print(" port ");
    Serial.println(BRIDGE_PORT);
    Serial.print("  PuTTY or telnet: Telnet to ");
    Serial.print(WiFi.localIP());
    Serial.print(", port ");
    Serial.println(BRIDGE_PORT);
    Serial.print("  RFC 2217 client: rfc2217://");
    Serial.print(WiFi.localIP());
    Serial.print(':');
    Serial.print(BRIDGE_PORT);
    Serial.println(" (pyserial)");
    Serial.print("  Serial port: " BRIDGE_WIRING ", ");
    print_settings();
    Serial.println("  Loopback test: join TX and RX, and what you type comes back");
  } else if (ev == OTELNET_ARDUINO_CONNECTED) {
    Serial.print("Client ");
    Serial.print(s_conn.client.remoteIP());
    Serial.println(" connected");
    s_session = session_start();
  } else if (ev == OTELNET_ARDUINO_REFUSED) {
    Serial.println("A client was turned away, told the serial port is busy");
  }
  if (s_session) {
    session_poll();
    if (s_over) {
      otelnet_arduino_close(&s_conn);
      s_session = false;
      Serial.print("Client gone: ");
      Serial.print(s_to_serial);
      Serial.print(" bytes to the serial port, ");
      Serial.print(s_from_serial);
      Serial.println(" from it");
    }
  }
}
