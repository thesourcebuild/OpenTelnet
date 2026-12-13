/**
 * @file client.ino
 * @brief OpenTelnet example on Arduino (ESP32 core 3.0 or later, Pico W / Pico 2 W with
 *        arduino-pico, UNO R4 WiFi): a Telnet client on the serial monitor. Serial (115200
 *        baud) is bridged to a Telnet host (CLIENT_HOST below): what the host sends is shown,
 *        what is typed goes to it, a key at a time or, while the client is in line mode, a
 *        line at a time edited here.
 *
 * Ctrl-] opens a small prompt: ayt, ip, brk, ao, tm (TIMING-MARK) or quit, then Enter. A
 * serial console can't report its window size, so the usual 80x24 is offered. Copy
 * wifi_credentials.example.h to wifi_credentials.h, next to this sketch, and set your network;
 * set the host below (it is not a credential).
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

#define CLIENT_HOST        "192.168.1.10"
#define CLIENT_PORT        2323
/* Take a subnegotiation for an option offered but not yet agreed, as BSD telnet does: for
 * hosts that send SEND without answering our WILL, such as telnetlib3's server. */
#define CLIENT_SB_WHILE_ASKED false
#define CONNECT_TIMEOUT_MS 10000UL
#define USB_WAIT_MS        3000UL
#define ESCAPE             0x1DU /* Ctrl-] */
#define INPUT_LINE_MAX           128U
#define COMMAND_MAX        16U

static otelnet_arduino_conn_t s_conn;
static otelnet_client_t s_cli;
static uint8_t s_rx[256];
static uint8_t s_sb[64];
static otelnet_slot_t s_slots[10];
static otelnet_naws_t s_naws;
static const char *const s_ttypes[] = {"VT100"};
static otelnet_ttype_t s_ttype;
static otelnet_linemode_t s_linemode;

static bool s_session;
static bool s_over;
static uint8_t s_line[INPUT_LINE_MAX];
static size_t s_line_len;
static bool s_commanding;
static char s_command[COMMAND_MAX + 1U];
static size_t s_command_len;

/** The answers to the prompt's commands; the rest stays quiet. */
static void on_event(otelnet_t *t, const otelnet_event_t *ev, void *ctx) {
  (void)t;
  (void)ctx;
  if (ev->type == OTELNET_EV_TIMING_MARK) {
    Serial.print(ev->timing_mark.will ? "\r\n[timing mark: WILL]\r\n" : "\r\n[timing mark: WONT]\r\n");
  }
}

static bool session_start(void) {
  otelnet_t *t = &s_cli.t;
  const otelnet_mem_t mem = {s_rx, sizeof(s_rx), s_sb, sizeof(s_sb), s_slots, 10U};
  otelnet_io_t io;
  bool ok;

  s_over = false;
  s_line_len = 0U;
  s_commanding = false;
  memset(&s_ttype, 0, sizeof(s_ttype));
  s_ttype.names = s_ttypes;
  s_ttype.count = 1U;
  memset(&s_linemode, 0, sizeof(s_linemode));
  otelnet_arduino_attach(&s_conn, t, &io);
  ok = (otelnet_client_init(&s_cli, &io, &mem) == OTELNET_OK) &&
       (otelnet_use(t, &otelnet_opt_naws, &s_naws, OTELNET_POLICY_LOCAL) == OTELNET_OK) &&
       (otelnet_use(t, &otelnet_opt_ttype, &s_ttype, OTELNET_POLICY_LOCAL) == OTELNET_OK) &&
       (otelnet_use(t, &otelnet_opt_linemode, &s_linemode, OTELNET_POLICY_LOCAL) == OTELNET_OK) &&
       (otelnet_client_set_window(&s_cli, 80U, 24U) == OTELNET_OK);
  otelnet_set_sb_while_asked(t, CLIENT_SB_WHILE_ASKED);
  otelnet_set_handler(t, on_event, NULL);

  return ok && (otelnet_client_negotiate(&s_cli) == OTELNET_OK);
}

/** A command typed at the prompt. */
static void run_command(void) {
  static const struct {
    const char *name;
    uint8_t cmd;
  } commands[] = {{"ayt", OTELNET_CMD_AYT}, {"ip", OTELNET_CMD_IP}, {"brk", OTELNET_CMD_BRK},
                  {"ao", OTELNET_CMD_AO}};
  bool known = (s_command_len == 0U);

  s_command[s_command_len] = '\0';
  for (size_t i = 0U; i < sizeof(commands) / sizeof(commands[0]) && !known; i++) {
    if (strcmp(s_command, commands[i].name) == 0) {
      known = true;
      (void)otelnet_client_send_command(&s_cli, commands[i].cmd);
    }
  }
  if (!known && strcmp(s_command, "tm") == 0) {
    known = true;
    (void)otelnet_send_timing_mark(&s_cli.t);
  } else if (!known && strcmp(s_command, "quit") == 0) {
    known = true;
    s_over = true;
  }
  if (!known) {
    Serial.print("Commands: ayt ip brk ao tm quit\r\n");
  }
}

/** One key typed on the serial monitor. */
static void on_key(uint8_t k) {
  if (s_commanding) {
    if (k == '\r' || k == '\n') {
      Serial.print("\r\n");
      s_commanding = false;
      run_command();
    } else if (k >= 0x20U && k < 0x7FU && s_command_len < COMMAND_MAX) {
      s_command[s_command_len++] = (char)k;
      Serial.write(k);
    }
  } else if (k == ESCAPE) {
    s_commanding = true;
    s_command_len = 0U;
    Serial.print("\r\ntelnet> ");
  } else if (otelnet_client_line_mode(&s_cli)) {
    /* Line mode: the line is edited here, and goes on Enter. */
    bool echo = otelnet_client_local_echo(&s_cli);

    if (otelnet_linemode_trap(&s_cli.t, k, NULL) != 0U) {
      s_line_len = 0U;
      s_over = (otelnet_client_send_key(&s_cli, k) != OTELNET_OK);
    } else if (k == '\r' || k == '\n') {
      if (echo) {
        Serial.print("\r\n");
      }
      s_over = (otelnet_client_send_line(&s_cli, s_line, s_line_len) != OTELNET_OK);
      s_line_len = 0U;
    } else if ((k == 0x08U || k == 0x7FU) && s_line_len > 0U) {
      s_line_len--;
      if (echo) {
        Serial.print("\b \b");
      }
    } else if (k >= 0x20U && k != 0x7FU && s_line_len < INPUT_LINE_MAX) {
      s_line[s_line_len++] = k;
      if (echo) {
        Serial.write(k);
      }
    }
  } else {
    s_over = (otelnet_client_send_key(&s_cli, k) != OTELNET_OK);
    if (!s_over && otelnet_client_local_echo(&s_cli) && k >= 0x20U && k != 0x7FU) {
      Serial.write(k);
    }
  }
}

void setup() {
  uint32_t start = (uint32_t)millis();

  Serial.begin(115200);
  while (!Serial && ((uint32_t)millis() - start) < USB_WAIT_MS) {
    /* Waiting for a serial monitor. */
  }
  Serial.println("Joining the WiFi network ...");
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  otelnet_arduino_init(&s_conn);
}

void loop() {
  if (!s_session && !s_over && WiFi.status() == WL_CONNECTED) {
    if (otelnet_arduino_connect(&s_conn, CLIENT_HOST, CLIENT_PORT, CONNECT_TIMEOUT_MS)) {
      Serial.println("Connected. The escape key is Ctrl-].");
      s_session = session_start();
    } else {
      Serial.println("Could not connect; trying again in 5 s");
      delay(5000);
    }
  }
  if (s_session) {
    uint8_t buf[64];
    int32_t n = otelnet_read_into(&s_cli.t, buf, sizeof(buf));

    while (n > 0) {
      Serial.write(buf, (size_t)n);
      n = otelnet_read_into(&s_cli.t, buf, sizeof(buf));
    }
    while (n >= 0 && !s_over && Serial.available() > 0) {
      on_key((uint8_t)Serial.read());
    }
    if (n < 0 || s_over) {
      otelnet_arduino_close(&s_conn);
      s_session = false;
      s_over = true; /* not again until reset */
      Serial.println("\r\nConnection closed.");
    }
  }
}
