/**
 * @file client.c
 * @brief OpenTelnet example: a Telnet client for the console (POSIX terminals, the Windows
 *        console with VT processing).
 *
 * The console is put in raw mode: each key goes to the client session
 * (examples/common/example_client.h), which sends it, or edits a line here in line mode. The
 * window size goes to the server (NAWS), and again on each resize; $TERM is the terminal type,
 * $USER (Windows: %USERNAME%) the USER variable. Ctrl-] opens the telnet> prompt.
 *
 *     otelnet_example_client host [port] [-a] [-c] [-v]
 *       port  2323 when left out
 *       -a    take a subnegotiation for an option offered but not yet agreed, as BSD telnet
 *             does (servers that send SEND without answering WILL, such as telnetlib3's)
 *       -c    offer COM-PORT (to an RFC 2217 access server such as the bridges)
 *       -v    show every event
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#if !defined(_WIN32)
/* The terminal's window size and SIGWINCH are outside POSIX: glibc's and macOS's own names. */
#define _DEFAULT_SOURCE 1
#define _DARWIN_C_SOURCE 1
#endif

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "example_client.h"
#include "example_desktop.h"
#include "otelnet_socket.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

/** @brief How long the loop waits on the server before it looks at the keyboard again. */
#define KEY_POLL_MS 20U

/** @brief The connect timeout. */
#define CONNECT_TIMEOUT_MS 10000U

/** @brief The line speed reported (TSPEED). */
#define LINE_SPEED 38400U

/** @brief Bytes of typed keys kept until the session takes them (a UTF-8 character's). */
#define KEY_QUEUE 8U

/** @brief The console. */
typedef struct {
#if defined(_WIN32)
  HANDLE in;           /**< Console input. */
  HANDLE out;          /**< Console output. */
  DWORD in_mode;       /**< The input mode to restore. */
  DWORD out_mode;      /**< The output mode to restore. */
  WCHAR high;          /**< The first half of a surrogate pair. */
#else
  struct termios saved; /**< The terminal's settings to restore. */
#endif
  uint8_t keys[KEY_QUEUE]; /**< Keys typed, not yet taken. */
  size_t key_count;        /**< How many. */
  bool resized;            /**< The window changed size. */
} console_t;

static console_t s_console;

#if !defined(_WIN32)
/** @brief Set by SIGWINCH; the loop reads the new size. */
static volatile sig_atomic_t s_winch = 0;
#endif

static bool console_open(console_t *con);
static void console_close(console_t *con);
static int32_t console_read_key(void *ctx);
static void console_write(void *ctx, const uint8_t *buf, size_t len);
static bool console_size(console_t *con, uint16_t *width, uint16_t *height);
static bool console_resized(console_t *con);
#if defined(_WIN32)
static void console_take_events(console_t *con);
static void console_queue_utf8(console_t *con, uint32_t cp);
#else
static void console_on_winch(int sig);
#endif

int main(int argc, char *argv[]) {
  static example_client_t client; /* about 1.5 KB: kept off the stack */
  example_client_config_t config;
  example_console_t console;
  otelnet_socket_conn_t conn;
  const char *host = NULL;
  uint16_t port = EXAMPLE_DEFAULT_PORT;
  uint16_t width = 80U;
  uint16_t height = 24U;
  bool args_ok = true;
  int rc = 1;

  (void)memset(&config, 0, sizeof(config));
  for (int i = 1; i < argc && args_ok; i++) {
    if (strcmp(argv[i], "-a") == 0) {
      config.sb_while_asked = true;
    } else if (strcmp(argv[i], "-c") == 0) {
      config.comport = true;
    } else if (strcmp(argv[i], "-v") == 0) {
      config.verbose = true;
    } else if (host == NULL) {
      host = argv[i];
    } else {
      args_ok = example_desktop_port(argv[i], &port);
    }
  }
  if (!args_ok || host == NULL) {
    (void)fprintf(stderr, "Usage: %s host [port] [-a] [-c] [-v]\n", argv[0]);
  } else if (otelnet_socket_connect(&conn, host, port, CONNECT_TIMEOUT_MS) != OTELNET_OK) {
    (void)fprintf(stderr, "Could not connect to %s port %u\n", host, (unsigned)port);
  } else if (!console_open(&s_console)) {
    (void)fprintf(stderr, "The console can't be put in raw mode\n");
    otelnet_socket_close(&conn);
  } else {
    otelnet_io_t io;

    (void)printf("Connected to %s. The escape key is Ctrl-].\r\n", host);
    (void)fflush(stdout);
    (void)console_size(&s_console, &width, &height);
    config.term = getenv("TERM");
#if defined(_WIN32)
    config.user = getenv("USERNAME");
#else
    config.user = getenv("USER");
#endif
    config.width = width;
    config.height = height;
    config.speed = LINE_SPEED;
    console.read_key = console_read_key;
    console.write = console_write;
    console.ctx = &s_console;
    otelnet_socket_attach(&conn, &client.cli.t, &io);
    if (example_client_start(&client, &io, &console, &config, example_desktop_now_ms) ==
        OTELNET_OK) {
      rc = 0;
      while ((otelnet_socket_wait(&conn, KEY_POLL_MS) >= 0) &&
             (example_client_poll(&client) == OTELNET_OK)) {
        if (console_resized(&s_console) && console_size(&s_console, &width, &height)) {
          example_client_set_window(&client, width, height);
        }
      }
    }
    otelnet_socket_close(&conn);
    console_close(&s_console);
    (void)printf("\nConnection closed.\n");
  }

  return rc;
}

#if defined(_WIN32)

/** @brief Raw input (every key, Ctrl-C included, as VT sequences) and VT output. */
static bool console_open(console_t *con) {
  bool ok;

  (void)memset(con, 0, sizeof(*con));
  con->in = GetStdHandle(STD_INPUT_HANDLE);
  con->out = GetStdHandle(STD_OUTPUT_HANDLE);
  ok = (GetConsoleMode(con->in, &con->in_mode) != 0) &&
       (GetConsoleMode(con->out, &con->out_mode) != 0) &&
       (SetConsoleMode(con->in, ENABLE_VIRTUAL_TERMINAL_INPUT | ENABLE_WINDOW_INPUT) != 0) &&
       (SetConsoleMode(con->out, con->out_mode | ENABLE_PROCESSED_OUTPUT |
                                     ENABLE_VIRTUAL_TERMINAL_PROCESSING |
                                     DISABLE_NEWLINE_AUTO_RETURN) != 0);
  (void)_setmode(_fileno(stdout), _O_BINARY); /* the server's CR LF as it is */

  return ok;
}

static void console_close(console_t *con) {
  (void)SetConsoleMode(con->in, con->in_mode);
  (void)SetConsoleMode(con->out, con->out_mode);
}

static bool console_size(console_t *con, uint16_t *width, uint16_t *height) {
  CONSOLE_SCREEN_BUFFER_INFO info;
  bool ok = (GetConsoleScreenBufferInfo(con->out, &info) != 0);

  if (ok) {
    *width = (uint16_t)(info.srWindow.Right - info.srWindow.Left + 1);
    *height = (uint16_t)(info.srWindow.Bottom - info.srWindow.Top + 1);
  }

  return ok;
}

static bool console_resized(console_t *con) {
  bool resized;

  console_take_events(con);
  resized = con->resized;
  con->resized = false;

  return resized;
}

/** @brief Take the console's waiting input events: keys into the queue, resizes noted. */
static void console_take_events(console_t *con) {
  DWORD waiting = 0U;

  (void)GetNumberOfConsoleInputEvents(con->in, &waiting);
  while (waiting > 0U && con->key_count + 4U <= KEY_QUEUE) {
    INPUT_RECORD record;
    DWORD got = 0U;

    if (ReadConsoleInputW(con->in, &record, 1U, &got) != 0 && got == 1U) {
      if (record.EventType == KEY_EVENT && record.Event.KeyEvent.bKeyDown &&
          record.Event.KeyEvent.uChar.UnicodeChar != 0U) {
        WCHAR ch = record.Event.KeyEvent.uChar.UnicodeChar;

        if (ch >= 0xD800U && ch <= 0xDBFFU) {
          con->high = ch;
        } else if (ch >= 0xDC00U && ch <= 0xDFFFU && con->high != 0U) {
          console_queue_utf8(con, 0x10000U + (((uint32_t)con->high - 0xD800U) << 10) +
                                      ((uint32_t)ch - 0xDC00U));
          con->high = 0U;
        } else {
          console_queue_utf8(con, (uint32_t)ch);
        }
      } else if (record.EventType == WINDOW_BUFFER_SIZE_EVENT) {
        con->resized = true;
      } else {
        /* Key releases, mouse and focus events. */
      }
    }
    waiting = 0U;
    (void)GetNumberOfConsoleInputEvents(con->in, &waiting);
  }
}

/** @brief A key's character, as UTF-8 bytes in the queue. */
static void console_queue_utf8(console_t *con, uint32_t cp) {
  if (cp < 0x80U) {
    con->keys[con->key_count++] = (uint8_t)cp;
  } else if (cp < 0x800U) {
    con->keys[con->key_count++] = (uint8_t)(0xC0U | (cp >> 6));
    con->keys[con->key_count++] = (uint8_t)(0x80U | (cp & 0x3FU));
  } else if (cp < 0x10000U) {
    con->keys[con->key_count++] = (uint8_t)(0xE0U | (cp >> 12));
    con->keys[con->key_count++] = (uint8_t)(0x80U | ((cp >> 6) & 0x3FU));
    con->keys[con->key_count++] = (uint8_t)(0x80U | (cp & 0x3FU));
  } else {
    con->keys[con->key_count++] = (uint8_t)(0xF0U | (cp >> 18));
    con->keys[con->key_count++] = (uint8_t)(0x80U | ((cp >> 12) & 0x3FU));
    con->keys[con->key_count++] = (uint8_t)(0x80U | ((cp >> 6) & 0x3FU));
    con->keys[con->key_count++] = (uint8_t)(0x80U | (cp & 0x3FU));
  }
}

#else

/** @brief Raw mode: no line editing, no echo, no signals from Ctrl-C (it goes to the server). */
static bool console_open(console_t *con) {
  struct termios raw;
  struct sigaction sa;
  bool ok;

  (void)memset(con, 0, sizeof(*con));
  ok = (tcgetattr(STDIN_FILENO, &con->saved) == 0);
  if (ok) {
    raw = con->saved;
    raw.c_iflag &= (tcflag_t) ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    raw.c_oflag &= (tcflag_t) ~OPOST;
    raw.c_lflag &= (tcflag_t) ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    raw.c_cflag &= (tcflag_t) ~(CSIZE | PARENB);
    raw.c_cflag |= CS8;
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    ok = (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == 0);
  }
  (void)memset(&sa, 0, sizeof(sa));
  sa.sa_handler = console_on_winch;
  (void)sigemptyset(&sa.sa_mask);
  (void)sigaction(SIGWINCH, &sa, NULL);

  return ok;
}

static void console_close(console_t *con) {
  (void)tcsetattr(STDIN_FILENO, TCSAFLUSH, &con->saved);
}

static bool console_size(console_t *con, uint16_t *width, uint16_t *height) {
  struct winsize ws;
  bool ok = (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) && (ws.ws_col > 0U);

  (void)con;
  if (ok) {
    *width = (uint16_t)ws.ws_col;
    *height = (uint16_t)ws.ws_row;
  }

  return ok;
}

static bool console_resized(console_t *con) {
  bool resized = (s_winch != 0);

  (void)con;
  s_winch = 0;

  return resized;
}

static void console_on_winch(int sig) {
  (void)sig;
  s_winch = 1;
}

#endif

/** @brief A key typed, or -1 (never waits). */
static int32_t console_read_key(void *ctx) {
  console_t *con = (console_t *)ctx;
  int32_t key = -1;

#if defined(_WIN32)
  console_take_events(con);
#else
  if (con->key_count == 0U) {
    struct pollfd pfd;

    pfd.fd = STDIN_FILENO;
    pfd.events = POLLIN;
    pfd.revents = 0;
    if (poll(&pfd, 1U, 0) > 0) {
      ssize_t n = read(STDIN_FILENO, con->keys, KEY_QUEUE);

      con->key_count = (n > 0) ? (size_t)n : 0U;
    }
  }
#endif
  if (con->key_count > 0U) {
    key = (int32_t)con->keys[0];
    con->key_count--;
    (void)memmove(con->keys, &con->keys[1], con->key_count);
  }

  return key;
}

static void console_write(void *ctx, const uint8_t *buf, size_t len) {
  (void)ctx;
  (void)fwrite(buf, 1U, len, stdout);
  (void)fflush(stdout);
}
