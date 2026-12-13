/**
 * @file otelnet_socket.c
 * @brief OpenTelnet's socket port (see otelnet_socket.h): POSIX sockets, Winsock and
 *        ESP-IDF's lwIP sockets.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

/* POSIX.1-2008 (poll, getaddrinfo, clock_gettime, nanosleep) in a strict C99 build. Asking
 * for POSIX hides the system's own additions, which the keepalive timing needs: macOS shows
 * SO_NOSIGPIPE and TCP_KEEPALIVE again with _DARWIN_C_SOURCE, FreeBSD and DragonFly show
 * TCP_KEEPIDLE, TCP_KEEPINTVL and TCP_KEEPCNT with __BSD_VISIBLE, NetBSD with
 * _NETBSD_SOURCE. */
#if !defined(_WIN32) && !defined(ESP_PLATFORM)
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1
#endif
#if (defined(__FreeBSD__) || defined(__DragonFly__)) && !defined(__BSD_VISIBLE)
#define __BSD_VISIBLE 1
#endif
#if defined(__NetBSD__) && !defined(_NETBSD_SOURCE)
#define _NETBSD_SOURCE 1
#endif
#endif

/*=======================================================================================
 * Includes
 *=======================================================================================*/

#include <string.h>

#include "otelnet_socket.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
/* fd_set holds as many sockets as one otelnet_socket_wait_any() waits on. */
#ifndef FD_SETSIZE
#define FD_SETSIZE OTELNET_SOCKET_WAIT_MAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <windows.h>
#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif
#else
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#if defined(ESP_PLATFORM)
#include <sys/poll.h>
#else
#include <poll.h>
#endif
#endif

/*=======================================================================================
 * Private Defines
 *=======================================================================================*/

#if defined(_WIN32) && (FD_SETSIZE < OTELNET_SOCKET_WAIT_MAX)
#error "FD_SETSIZE is set below OTELNET_SOCKET_WAIT_MAX"
#endif

#if !defined(_WIN32) && !defined(MSG_NOSIGNAL) && !defined(SO_NOSIGPIPE)
#error "This system has neither MSG_NOSIGNAL nor SO_NOSIGPIPE: a send could raise SIGPIPE"
#endif

/* Keepalive's timing (OTELNET_SOCKET_KEEPALIVE_*) is what drops a peer that vanished within
 * about a minute and a half; the system's own default is often two hours or more. */
#if !defined(_WIN32) && !defined(TCP_KEEPIDLE) && !defined(TCP_KEEPALIVE)
#error "This system has neither TCP_KEEPIDLE nor TCP_KEEPALIVE: no keepalive idle time"
#endif
#if !defined(_WIN32) && !defined(TCP_KEEPINTVL)
#error "This system has no TCP_KEEPINTVL: no keepalive probe interval"
#endif
#if !defined(_WIN32) && !defined(TCP_KEEPCNT)
#error "This system has no TCP_KEEPCNT: no keepalive probe count"
#endif

/** @brief The most bytes one recv() or send() call is given (a count the result can hold). */
#define OTELNET_SOCKET_IO_MAX 0x7FFFFFFFU

/** @brief The most clients one otelnet_socket_refuse_waiting() call turns away (a flood of
 *         connections can't hold the session's loop there). */
#define OTELNET_SOCKET_REFUSE_MAX 8

/** @brief The longest one sleep, in milliseconds: a longer one is slept in pieces (Windows'
 *         Sleep() takes 0xFFFFFFFF as "forever", ESP-IDF's usleep() counts microseconds in
 *         32 bits, about 71 minutes). */
#define OTELNET_SOCKET_SLEEP_MAX_MS 3600000U

#if defined(MSG_NOSIGNAL)
/** @brief A failed send reports an error instead of raising SIGPIPE (Linux, BSD, lwIP). */
#define OTELNET_SOCKET_SEND_FLAGS MSG_NOSIGNAL
#else
/** @brief No flag: Winsock has no SIGPIPE, and macOS sets SO_NOSIGPIPE on the socket. */
#define OTELNET_SOCKET_SEND_FLAGS 0
#endif

/*=======================================================================================
 * Private Types
 *=======================================================================================*/

/** @brief What socket_wait_fd() waits for. */
typedef enum {
  SOCKET_FOR_INPUT,  /**< Input, a client to accept, the peer's close or an error. */
  SOCKET_FOR_ROOM,   /**< Room to send. */
  SOCKET_FOR_CONNECT /**< A connect() that completes or fails. */
} socket_wait_for_t;

/*=======================================================================================
 * Private Function Prototypes
 *=======================================================================================*/

static int8_t socket_startup(void);
static void socket_cleanup(void);
static otelnet_socket_fd_t socket_open(int family, int type, int protocol);
static otelnet_socket_fd_t socket_accept_raw(otelnet_socket_fd_t listener);
static void socket_no_inherit(otelnet_socket_fd_t fd);
static void socket_close_raw(otelnet_socket_fd_t fd);
static bool socket_would_block(void);
static bool socket_interrupted(void);
static bool socket_in_progress(void);
static bool socket_accept_transient(void);
static bool socket_nonblocking(otelnet_socket_fd_t fd);
static bool socket_setup(otelnet_socket_fd_t fd);
static void socket_keepalive(otelnet_socket_fd_t fd);
static bool socket_alive(otelnet_socket_fd_t fd);
static int32_t socket_error(otelnet_socket_fd_t fd);
static uint64_t socket_now_ms(void);
static void socket_sleep_ms(uint32_t ms);
static int32_t socket_wait_fd(otelnet_socket_fd_t fd, socket_wait_for_t what,
                              uint32_t timeout_ms);
static otelnet_socket_fd_t socket_try_connect(const struct addrinfo *ai, uint64_t deadline);
static void socket_port_text(uint16_t port, char text[6]);
static int32_t socket_recv(void *ctx, uint8_t *buf, size_t max);
static int32_t socket_send(void *ctx, const uint8_t *buf, size_t len);

/*=======================================================================================
 * Public Functions
 *=======================================================================================*/

void otelnet_socket_init(otelnet_socket_conn_t *conn) {
  if (conn != NULL) {
    conn->fd = OTELNET_SOCKET_INVALID;
    conn->t = NULL;
    conn->ready = false;
  }
}

int8_t otelnet_socket_listen(otelnet_socket_conn_t *listener, uint16_t port, int32_t backlog) {
  int8_t rc = OTELNET_ERR;

  if (listener != NULL && backlog > 0) {
    otelnet_socket_init(listener);
    if (socket_startup() == OTELNET_OK) {
      otelnet_socket_fd_t fd = socket_open(AF_INET, SOCK_STREAM, IPPROTO_TCP);

      if (fd != OTELNET_SOCKET_INVALID) {
        struct sockaddr_in addr;
#if defined(_WIN32)
        /* SO_REUSEADDR on Windows would let another process bind the same port. */
        BOOL yes = TRUE;

        (void)setsockopt((SOCKET)fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&yes,
                         (int)sizeof(yes));
#else
        int yes = 1;

        (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, (socklen_t)sizeof(yes));
#endif
        (void)memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = htons(port);
#if defined(_WIN32)
        if (bind((SOCKET)fd, (const struct sockaddr *)&addr, (int)sizeof(addr)) == 0 &&
            listen((SOCKET)fd, (int)backlog) == 0 && socket_nonblocking(fd)) {
#else
        if (bind(fd, (const struct sockaddr *)&addr, (socklen_t)sizeof(addr)) == 0 &&
            listen(fd, (int)backlog) == 0 && socket_nonblocking(fd)) {
#endif
          listener->fd = fd;
          rc = OTELNET_OK;
        } else {
          socket_close_raw(fd);
        }
      }
      if (rc != OTELNET_OK) {
        socket_cleanup();
      }
    }
  }

  return rc;
}

uint16_t otelnet_socket_port(const otelnet_socket_conn_t *conn) {
  uint16_t port = 0U;

  if (conn != NULL && conn->fd != OTELNET_SOCKET_INVALID) {
    struct sockaddr_storage local;
#if defined(_WIN32)
    int len = (int)sizeof(local);
    bool known = (getsockname((SOCKET)conn->fd, (struct sockaddr *)&local, &len) == 0);
#else
    socklen_t len = (socklen_t)sizeof(local);
    bool known = (getsockname(conn->fd, (struct sockaddr *)&local, &len) == 0);
#endif

    if (known && local.ss_family == AF_INET) {
      port = ntohs(((const struct sockaddr_in *)(const void *)&local)->sin_port);
    } else if (known && local.ss_family == AF_INET6) {
      port = ntohs(((const struct sockaddr_in6 *)(const void *)&local)->sin6_port);
    } else {
      /* Not a TCP/IP socket. */
    }
  }

  return port;
}

int32_t otelnet_socket_accept(otelnet_socket_conn_t *listener, uint32_t timeout_ms,
                              otelnet_socket_conn_t *conn) {
  int32_t rc = OTELNET_ERR;

  if (listener != NULL && conn != NULL && listener->fd != OTELNET_SOCKET_INVALID) {
    int32_t ready = socket_wait_fd(listener->fd, SOCKET_FOR_INPUT, timeout_ms);

    otelnet_socket_init(conn);
    if (ready == 0) {
      rc = 0;
    } else if (ready > 0) {
      otelnet_socket_fd_t fd = socket_accept_raw(listener->fd);

      if (fd == OTELNET_SOCKET_INVALID) {
        /* The client left before it was accepted, or another call took it: none came. */
        rc = socket_accept_transient() ? 0 : OTELNET_ERR;
      } else if (socket_startup() != OTELNET_OK) {
        socket_close_raw(fd);
      } else if (!socket_setup(fd)) {
        socket_close_raw(fd);
        socket_cleanup();
      } else {
        conn->fd = fd;
        rc = 1;
      }
    } else {
      /* The wait failed. */
    }
    if (rc == OTELNET_ERR) {
      /* An error that persists (no descriptors left) would otherwise spin the caller's loop. */
      socket_sleep_ms(OTELNET_SOCKET_ACCEPT_BACKOFF_MS);
    }
  }

  return rc;
}

int32_t otelnet_socket_refuse_waiting(otelnet_socket_conn_t *listener) {
  int32_t refused = 0;
  bool more = (listener != NULL) && (listener->fd != OTELNET_SOCKET_INVALID);

  while (more && refused < OTELNET_SOCKET_REFUSE_MAX) {
    more = (socket_wait_fd(listener->fd, SOCKET_FOR_INPUT, 0U) > 0);
    if (more) {
      otelnet_socket_fd_t fd = socket_accept_raw(listener->fd);

      more = (fd != OTELNET_SOCKET_INVALID);
      if (more) {
        socket_close_raw(fd);
        refused++;
      }
    }
  }

  return refused;
}

int8_t otelnet_socket_connect(otelnet_socket_conn_t *conn, const char *host, uint16_t port,
                              uint32_t timeout_ms) {
  int8_t rc = OTELNET_ERR;

  if (conn != NULL && host != NULL && port != 0U) {
    otelnet_socket_init(conn);
    if (socket_startup() == OTELNET_OK) {
      struct addrinfo hints;
      struct addrinfo *list = NULL;
      char service[6];

      (void)memset(&hints, 0, sizeof(hints));
      hints.ai_family = AF_UNSPEC;
      hints.ai_socktype = SOCK_STREAM;
      hints.ai_protocol = IPPROTO_TCP;
      socket_port_text(port, service);
      if (getaddrinfo(host, service, &hints, &list) == 0) {
        /* The time counts from here. The first address is always tried; with 0, every one
         * is, without waiting. */
        uint64_t deadline = socket_now_ms() + timeout_ms;

        for (const struct addrinfo *ai = list;
             ai != NULL && conn->fd == OTELNET_SOCKET_INVALID &&
             (ai == list || timeout_ms == 0U || socket_now_ms() < deadline);
             ai = ai->ai_next) {
          conn->fd = socket_try_connect(ai, deadline);
        }
        freeaddrinfo(list);
      }
      if (conn->fd != OTELNET_SOCKET_INVALID) {
        rc = OTELNET_OK;
      } else {
        socket_cleanup();
      }
    }
  }

  return rc;
}

void otelnet_socket_attach(otelnet_socket_conn_t *conn, otelnet_t *t, otelnet_io_t *io) {
  if (conn != NULL && io != NULL) {
    conn->t = t;
    io->ctx = conn;
    io->recv = socket_recv;
    io->send = socket_send;
    io->flush = NULL; /* send() transmits at once (TCP_NODELAY) */
  }
}

int32_t otelnet_socket_wait(const otelnet_socket_conn_t *conn, uint32_t timeout_ms) {
  int32_t rc = OTELNET_ERR;

  if (conn != NULL && conn->fd != OTELNET_SOCKET_INVALID) {
    if (conn->t != NULL && otelnet_pending(conn->t)) {
      rc = 1; /* input decoded but not yet taken: no wait */
    } else {
      rc = socket_wait_fd(conn->fd, SOCKET_FOR_INPUT, timeout_ms);
    }
  }

  return rc;
}

int32_t otelnet_socket_wait_any(otelnet_socket_conn_t *const conns[], size_t n,
                                uint32_t timeout_ms) {
  int32_t rc = OTELNET_ERR;

  if (conns != NULL && n <= OTELNET_SOCKET_WAIT_MAX) {
    int32_t ready = 0;
    size_t in_use = 0U;
    uint32_t wait_ms = timeout_ms;

    /* Input decoded but not yet taken needs no wait; the others are still checked. */
    for (size_t i = 0U; i < n; i++) {
      otelnet_socket_conn_t *c = conns[i];

      if (c != NULL) {
        c->ready = (c->fd != OTELNET_SOCKET_INVALID) && (c->t != NULL) && otelnet_pending(c->t);
        if (c->ready) {
          ready++;
        }
        if (c->fd != OTELNET_SOCKET_INVALID) {
          in_use++;
        }
      }
    }
    if (ready > 0) {
      wait_ms = 0U;
    }
    if (in_use == 0U) {
      /* Nothing to wait on: an empty wait is a sleep. */
      socket_sleep_ms(wait_ms);
      rc = 0;
    } else {
#if defined(_WIN32)
      fd_set readable;
      struct timeval tv;
      int found;

      FD_ZERO(&readable);
      for (size_t i = 0U; i < n; i++) {
        if (conns[i] != NULL && conns[i]->fd != OTELNET_SOCKET_INVALID) {
          FD_SET((SOCKET)conns[i]->fd, &readable);
        }
      }
      tv.tv_sec = (long)(wait_ms / 1000U);
      tv.tv_usec = (long)((wait_ms % 1000U) * 1000U);
      found = select(0, &readable, NULL, NULL, &tv);
      if (found >= 0 || socket_interrupted()) {
        rc = ready;
        for (size_t i = 0U; i < n && found > 0; i++) {
          otelnet_socket_conn_t *c = conns[i];

          if (c != NULL && c->fd != OTELNET_SOCKET_INVALID && !c->ready &&
              FD_ISSET((SOCKET)c->fd, &readable)) {
            c->ready = true;
            rc++;
          }
        }
      }
#else
      struct pollfd fds[OTELNET_SOCKET_WAIT_MAX];
      int found;

      for (size_t i = 0U; i < n; i++) {
        /* A negative descriptor is skipped by poll(). */
        fds[i].fd = (conns[i] != NULL) ? conns[i]->fd : OTELNET_SOCKET_INVALID;
        fds[i].events = POLLIN;
        fds[i].revents = 0;
      }
      found = poll(fds, (nfds_t)n, (wait_ms > 0x7FFFFFFFU) ? 0x7FFFFFFF : (int)wait_ms);
      if (found >= 0 || socket_interrupted()) {
        rc = ready;
        for (size_t i = 0U; i < n && found > 0; i++) {
          otelnet_socket_conn_t *c = conns[i];

          /* Input, the peer's close or an error: the next decoding call reports which. */
          if (c != NULL && c->fd != OTELNET_SOCKET_INVALID && !c->ready && fds[i].revents != 0) {
            c->ready = true;
            rc++;
          }
        }
      }
#endif
    }
  }

  return rc;
}

void otelnet_socket_close(otelnet_socket_conn_t *conn) {
  if (conn != NULL) {
    if (conn->t != NULL) {
      otelnet_end(conn->t);
    }
    if (conn->fd != OTELNET_SOCKET_INVALID) {
      socket_close_raw(conn->fd);
      socket_cleanup();
    }
    otelnet_socket_init(conn);
  }
}

/*=======================================================================================
 * Private Functions
 *=======================================================================================*/

/* Platform --------------------------------------------------------------------------*/

/** @brief Take a Winsock reference for one socket (nothing to do elsewhere). */
static int8_t socket_startup(void) {
  int8_t rc = OTELNET_OK;
#if defined(_WIN32)
  WSADATA wsa;

  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    rc = OTELNET_ERR;
  }
#endif

  return rc;
}

/** @brief Give back the Winsock reference of a socket that was closed. */
static void socket_cleanup(void) {
#if defined(_WIN32)
  (void)WSACleanup();
#endif
}

/**
 * @brief Open a socket that the programs this process starts don't inherit (a server that
 *        runs one per session would hand each the listening socket and every other client's).
 * @return The socket, or @c OTELNET_SOCKET_INVALID.
 */
static otelnet_socket_fd_t socket_open(int family, int type, int protocol) {
#if defined(_WIN32)
  SOCKET made = WSASocketW(family, type, protocol, NULL, 0U,
                           WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
  otelnet_socket_fd_t fd;

  if (made == INVALID_SOCKET && WSAGetLastError() == WSAEINVAL) {
    /* Windows before 7 SP1 has no such flag: the handle is changed instead. */
    made = WSASocketW(family, type, protocol, NULL, 0U, WSA_FLAG_OVERLAPPED);
    socket_no_inherit((otelnet_socket_fd_t)made);
  }
  fd = (otelnet_socket_fd_t)made;
#elif defined(SOCK_CLOEXEC) && !defined(ESP_PLATFORM)
  otelnet_socket_fd_t fd = socket(family, type | SOCK_CLOEXEC, protocol);
#else
  otelnet_socket_fd_t fd = socket(family, type, protocol);

  socket_no_inherit(fd);
#endif

  return fd;
}

/** @brief Accept a client waiting on @p listener, as a socket the programs this process
 *         starts don't inherit. */
static otelnet_socket_fd_t socket_accept_raw(otelnet_socket_fd_t listener) {
#if defined(_WIN32)
  otelnet_socket_fd_t fd = (otelnet_socket_fd_t)accept((SOCKET)listener, NULL, NULL);
#else
  otelnet_socket_fd_t fd = accept(listener, NULL, NULL);
#endif

  /* POSIX.1-2008 has no accept4(): the flag follows at once. */
  socket_no_inherit(fd);

  return fd;
}

/** @brief Keep @p fd from the programs this process starts. Nothing is called for
 *         @c OTELNET_SOCKET_INVALID: the error the caller reads next is still the failure's. */
static void socket_no_inherit(otelnet_socket_fd_t fd) {
#if defined(_WIN32)
  if (fd != OTELNET_SOCKET_INVALID) {
    (void)SetHandleInformation((HANDLE)fd, HANDLE_FLAG_INHERIT, 0U);
  }
#elif defined(ESP_PLATFORM)
  (void)fd; /* no programs to start */
#else
  if (fd != OTELNET_SOCKET_INVALID) {
    int flags = fcntl(fd, F_GETFD, 0);

    if (flags >= 0) {
      (void)fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
    }
  }
#endif
}

/** @brief Close a socket. */
static void socket_close_raw(otelnet_socket_fd_t fd) {
#if defined(_WIN32)
  (void)closesocket((SOCKET)fd);
#else
  (void)close(fd);
#endif
}

/** @brief Whether the last socket call found nothing to do now (no input, no room). */
static bool socket_would_block(void) {
#if defined(_WIN32)
  bool rc = (WSAGetLastError() == WSAEWOULDBLOCK);
#else
  bool rc = (errno == EWOULDBLOCK) || (errno == EAGAIN);
#endif

  return rc;
}

/** @brief Whether the last socket call was interrupted by a signal (call it again). */
static bool socket_interrupted(void) {
#if defined(_WIN32)
  bool rc = (WSAGetLastError() == WSAEINTR);
#else
  bool rc = (errno == EINTR);
#endif

  return rc;
}

/** @brief Whether the last connect() is still going on in the background. */
static bool socket_in_progress(void) {
#if defined(_WIN32)
  bool rc = (WSAGetLastError() == WSAEWOULDBLOCK);
#else
  bool rc = (errno == EINPROGRESS) || (errno == EINTR);
#endif

  return rc;
}

/** @brief Whether the last accept() failed for this client only (it reset or left). */
static bool socket_accept_transient(void) {
#if defined(_WIN32)
  bool rc = socket_would_block() || socket_interrupted() || (WSAGetLastError() == WSAECONNRESET);
#else
  bool rc = socket_would_block() || socket_interrupted() || (errno == ECONNABORTED);
#endif

  return rc;
}

/** @brief Make a socket non-blocking. */
static bool socket_nonblocking(otelnet_socket_fd_t fd) {
#if defined(_WIN32)
  u_long on = 1U;
  /* FIONBIO is an unsigned constant, ioctlsocket() takes a long: the API's own conversion. */
  bool rc = (ioctlsocket((SOCKET)fd, (long)FIONBIO, &on) == 0);
#else
  int flags = fcntl(fd, F_GETFL, 0);
  bool rc = (flags >= 0) && (fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0);
#endif

  return rc;
}

/**
 * @brief Set up a connected socket: non-blocking, no Nagle delay, urgent data in the stream,
 *        keepalive, no SIGPIPE.
 * @return false when it can't be made non-blocking (it would block the session).
 */
static bool socket_setup(otelnet_socket_fd_t fd) {
  bool ok = socket_nonblocking(fd);
#if defined(_WIN32)
  BOOL on = TRUE;

  (void)setsockopt((SOCKET)fd, IPPROTO_TCP, TCP_NODELAY, (const char *)&on, (int)sizeof(on));
  /* A Synch's DM, sent as urgent data, is decoded in its place (not taken out of the stream,
   * leaving IAC to swallow the byte after it). */
  (void)setsockopt((SOCKET)fd, SOL_SOCKET, SO_OOBINLINE, (const char *)&on, (int)sizeof(on));
#else
  int on = 1;

  (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, (socklen_t)sizeof(on));
#if !defined(ESP_PLATFORM)
  /* As on Windows. lwIP has no out-of-band data: urgent data stays in the stream there. */
  (void)setsockopt(fd, SOL_SOCKET, SO_OOBINLINE, &on, (socklen_t)sizeof(on));
#endif
#if !defined(MSG_NOSIGNAL)
  /* macOS: the socket itself never raises SIGPIPE. */
  (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, (socklen_t)sizeof(on));
#endif
#endif
  socket_keepalive(fd);

  return ok;
}

/** @brief Turn on TCP keepalive with OpenTelnet's timing (OTELNET_SOCKET_KEEPALIVE_*). */
static void socket_keepalive(otelnet_socket_fd_t fd) {
#if defined(_WIN32)
  struct tcp_keepalive keepalive;
  DWORD returned = 0U;

  /* On and its timing, on every Windows version. */
  keepalive.onoff = 1U;
  keepalive.keepalivetime = OTELNET_SOCKET_KEEPALIVE_IDLE_S * 1000U;
  keepalive.keepaliveinterval = OTELNET_SOCKET_KEEPALIVE_INTERVAL_S * 1000U;
  (void)WSAIoctl((SOCKET)fd, SIO_KEEPALIVE_VALS, &keepalive, (DWORD)sizeof(keepalive), NULL, 0U,
                 &returned, NULL, NULL);
#ifdef TCP_KEEPCNT
  {
    DWORD count = OTELNET_SOCKET_KEEPALIVE_COUNT;

    (void)setsockopt((SOCKET)fd, IPPROTO_TCP, TCP_KEEPCNT, (const char *)&count,
                     (int)sizeof(count));
  }
#endif
#else
  int on = 1;
  int idle = (int)OTELNET_SOCKET_KEEPALIVE_IDLE_S;
  int interval = (int)OTELNET_SOCKET_KEEPALIVE_INTERVAL_S;
  int count = (int)OTELNET_SOCKET_KEEPALIVE_COUNT;

  (void)setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, (socklen_t)sizeof(on));
#if defined(TCP_KEEPIDLE)
  (void)setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, (socklen_t)sizeof(idle));
#else
  /* macOS: the idle time's name there. */
  (void)setsockopt(fd, IPPROTO_TCP, TCP_KEEPALIVE, &idle, (socklen_t)sizeof(idle));
#endif
  (void)setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &interval, (socklen_t)sizeof(interval));
  (void)setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &count, (socklen_t)sizeof(count));
#endif
}

/**
 * @brief Whether a connection with nothing to read still has its peer. On lwIP a reset
 *        connection can read as "nothing yet"; it has no peer any more.
 */
static bool socket_alive(otelnet_socket_fd_t fd) {
#if defined(ESP_PLATFORM)
  struct sockaddr_storage peer;
  socklen_t len = (socklen_t)sizeof(peer);
  bool rc = (getpeername(fd, (struct sockaddr *)&peer, &len) == 0);
#else
  bool rc = true;

  (void)fd;
#endif

  return rc;
}

/** @brief A socket's pending error (SO_ERROR): 0 for none. */
static int32_t socket_error(otelnet_socket_fd_t fd) {
  int err = 0;
#if defined(_WIN32)
  int len = (int)sizeof(err);

  if (getsockopt((SOCKET)fd, SOL_SOCKET, SO_ERROR, (char *)&err, &len) != 0) {
    err = -1;
  }
#else
  socklen_t len = (socklen_t)sizeof(err);

  if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0) {
    err = -1;
  }
#endif

  return (int32_t)err;
}

/** @brief A monotonic clock, in milliseconds. */
static uint64_t socket_now_ms(void) {
#if defined(_WIN32)
  uint64_t now = (uint64_t)GetTickCount64();
#else
  struct timespec ts;
  uint64_t now;

  (void)clock_gettime(CLOCK_MONOTONIC, &ts);
  now = ((uint64_t)ts.tv_sec * 1000U) + ((uint64_t)ts.tv_nsec / 1000000U);
#endif

  return now;
}

/** @brief Sleep @p ms milliseconds (0: give up the rest of the time slice). */
static void socket_sleep_ms(uint32_t ms) {
  uint32_t left = ms;

  do {
    uint32_t piece = (left > OTELNET_SOCKET_SLEEP_MAX_MS) ? OTELNET_SOCKET_SLEEP_MAX_MS : left;
#if defined(_WIN32)
    Sleep((DWORD)piece);
#elif defined(ESP_PLATFORM)
    (void)usleep((useconds_t)(piece * 1000U));
#else
    struct timespec ts;

    ts.tv_sec = (time_t)(piece / 1000U);
    ts.tv_nsec = (long)((piece % 1000U) * 1000000U);
    (void)nanosleep(&ts, NULL);
#endif
    left -= piece;
  } while (left > 0U);
}

/**
 * @brief Wait until @p fd has what @p what asks for, or @p timeout_ms has passed. An error or
 *        the peer's close counts as ready: the next call on the socket reports it.
 * @return 1 when ready, 0 on timeout (or a signal), -1 when the wait failed.
 */
static int32_t socket_wait_fd(otelnet_socket_fd_t fd, socket_wait_for_t what,
                              uint32_t timeout_ms) {
  int32_t rc;
#if defined(_WIN32)
  fd_set wanted;
  fd_set failed;
  struct timeval tv;
  int found;

  FD_ZERO(&wanted);
  FD_ZERO(&failed);
  FD_SET((SOCKET)fd, &wanted);
  FD_SET((SOCKET)fd, &failed);
  tv.tv_sec = (long)(timeout_ms / 1000U);
  tv.tv_usec = (long)((timeout_ms % 1000U) * 1000U);
  if (what == SOCKET_FOR_INPUT) {
    found = select(0, &wanted, NULL, NULL, &tv);
  } else if (what == SOCKET_FOR_ROOM) {
    found = select(0, NULL, &wanted, NULL, &tv);
  } else {
    /* A failed connect() is reported among the exceptions, not as writable. Only a connect
     * looks there: unread urgent data is reported there too, and would end every wait. */
    found = select(0, NULL, &wanted, &failed, &tv);
  }
  rc = (found > 0) ? 1 : (((found == 0) || socket_interrupted()) ? 0 : -1);
#else
  struct pollfd pfd;
  int found;

  pfd.fd = fd;
  pfd.events = (what == SOCKET_FOR_INPUT) ? POLLIN : POLLOUT;
  pfd.revents = 0;
  found = poll(&pfd, 1U, (timeout_ms > 0x7FFFFFFFU) ? 0x7FFFFFFF : (int)timeout_ms);
  rc = (found > 0) ? 1 : (((found == 0) || socket_interrupted()) ? 0 : -1);
#endif

  return rc;
}

/**
 * @brief Connect to one address, waiting until @p deadline.
 * @return The connected socket, set up, or @c OTELNET_SOCKET_INVALID.
 */
static otelnet_socket_fd_t socket_try_connect(const struct addrinfo *ai, uint64_t deadline) {
  otelnet_socket_fd_t result = OTELNET_SOCKET_INVALID;
  otelnet_socket_fd_t fd = socket_open(ai->ai_family, ai->ai_socktype, ai->ai_protocol);

  if (fd != OTELNET_SOCKET_INVALID) {
    bool ok = socket_setup(fd);
#if defined(_WIN32)
    bool started = ok && (connect((SOCKET)fd, ai->ai_addr, (int)ai->ai_addrlen) == 0);
#else
    bool started = ok && (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0);
#endif

    if (ok && !started) {
      /* Non-blocking: the connection completes in the background. It is checked at least
       * once (a deadline already passed: without waiting); a wait a signal cut short goes
       * on for the time left. */
      int32_t ready = 0;
      bool waiting = socket_in_progress();

      while (waiting) {
        uint64_t now = socket_now_ms();
        uint32_t left = (now < deadline) ? (uint32_t)(deadline - now) : 0U;

        ready = socket_wait_fd(fd, SOCKET_FOR_CONNECT, left);
        waiting = (ready == 0) && (socket_now_ms() < deadline);
      }
      ok = (ready > 0) && (socket_error(fd) == 0);
    }
    if (ok) {
      result = fd;
    } else {
      socket_close_raw(fd);
    }
  }

  return result;
}

/** @brief @p port in decimal, for getaddrinfo(). */
static void socket_port_text(uint16_t port, char text[6]) {
  char digits[5];
  size_t n = 0U;
  uint16_t rest = port;

  do {
    digits[n] = (char)('0' + (rest % 10U));
    rest = (uint16_t)(rest / 10U);
    n++;
  } while (rest != 0U);
  for (size_t i = 0U; i < n; i++) {
    text[i] = digits[n - 1U - i];
  }
  text[n] = '\0';
}

/* Connection I/O (otelnet_io_t) ------------------------------------------------------*/

/**
 * @brief Take what the peer has sent so far, without waiting.
 * @return Bytes received (>0), 0 when none is waiting, or @c OTELNET_ERR when the peer closed
 *         the connection or it failed.
 */
static int32_t socket_recv(void *ctx, uint8_t *buf, size_t max) {
  const otelnet_socket_conn_t *conn = (const otelnet_socket_conn_t *)ctx;
  int32_t rc = OTELNET_ERR;

  if (conn->fd != OTELNET_SOCKET_INVALID) {
    size_t want = (max > OTELNET_SOCKET_IO_MAX) ? OTELNET_SOCKET_IO_MAX : max;
#if defined(_WIN32)
    int n = recv((SOCKET)conn->fd, (char *)buf, (int)want, 0);
#else
    ssize_t n = recv(conn->fd, buf, want, 0);
#endif

    if (n > 0) {
      rc = (int32_t)n;
    } else if (n == 0) {
      /* The peer closed the connection. */
    } else if (socket_would_block() || socket_interrupted()) {
      rc = socket_alive(conn->fd) ? 0 : OTELNET_ERR;
    } else {
      /* Reset, or another error. */
    }
  }

  return rc;
}

/**
 * @brief Send all of @p buf, waiting for room, until @c OTELNET_SOCKET_SEND_DEADLINE_MS has
 *        passed since the call began.
 * @return @p len, or @c OTELNET_ERR.
 */
static int32_t socket_send(void *ctx, const uint8_t *buf, size_t len) {
  const otelnet_socket_conn_t *conn = (const otelnet_socket_conn_t *)ctx;
  uint64_t deadline = socket_now_ms() + OTELNET_SOCKET_SEND_DEADLINE_MS;
  size_t sent = 0U;
  bool ok = (conn->fd != OTELNET_SOCKET_INVALID) && (len <= OTELNET_SOCKET_IO_MAX);

  while (ok && sent < len) {
#if defined(_WIN32)
    int n = send((SOCKET)conn->fd, (const char *)&buf[sent], (int)(len - sent),
                 OTELNET_SOCKET_SEND_FLAGS);
#else
    ssize_t n = send(conn->fd, &buf[sent], len - sent, OTELNET_SOCKET_SEND_FLAGS);
#endif

    if (n > 0) {
      sent += (size_t)n;
    } else if (n < 0 && socket_interrupted()) {
      /* Nothing sent: again. */
    } else if (n < 0 && socket_would_block()) {
      uint64_t now = socket_now_ms();

      /* No room: wait for the peer to take some, within the call's deadline. */
      ok = (now < deadline) &&
           (socket_wait_fd(conn->fd, SOCKET_FOR_ROOM, (uint32_t)(deadline - now)) >= 0);
    } else {
      ok = false; /* the peer is gone, or another error */
    }
  }

  return ok ? (int32_t)len : OTELNET_ERR;
}

/*################################### END OF FILE ######################################*/
