/**
 * @file otelnet_pico_w.c
 * @brief OpenTelnet's port for the Pico W and Pico 2 W (see otelnet_pico_w.h).
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

/*=======================================================================================
 * Includes
 *=======================================================================================*/

#include <string.h>

#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#if LWIP_DNS
#include "lwip/dns.h"
#endif
#include "pico/cyw43_arch.h"
#include "pico/time.h"

#include "otelnet_pico_w.h"

/*=======================================================================================
 * Private Defines
 *=======================================================================================*/

/** @defgroup OTelnet_Pico_State A connection's state (otelnet_pico_conn_t.state)
 *  @{
 */
#define PICO_STATE_IDLE       0U /**< Unused, or closed. */
#define PICO_STATE_RESOLVING  1U /**< Connecting: the name is being resolved. */
#define PICO_STATE_CONNECTING 2U /**< Connecting: the SYN is out. */
#define PICO_STATE_CONNECTED  3U /**< Connected (accepted, or connected as a client). */
#define PICO_STATE_FAILED     4U /**< Connecting failed. */
/** @} */

/** @brief The most bytes one tcp_write() or tcp_recved() call takes. */
#define PICO_U16_MAX 0xFFFFU

/*=======================================================================================
 * Private Function Prototypes
 *=======================================================================================*/

static uint32_t pico_now_ms(void);
static void pico_setup(otelnet_pico_conn_t *conn, struct tcp_pcb *pcb);
static void pico_detach(struct tcp_pcb *pcb);
static err_t pico_close_pcb(struct tcp_pcb *pcb);
static void pico_start_connect(otelnet_pico_conn_t *conn);
static void pico_recved(struct tcp_pcb *pcb, size_t len);
static void pico_drop_input(otelnet_pico_conn_t *conn);
static void pico_ring_fill(otelnet_pico_conn_t *conn);
static size_t pico_ring_take(otelnet_pico_conn_t *conn, uint8_t *dst, size_t max);
static err_t pico_recv_cb(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err);
static void pico_err_cb(void *arg, err_t err);
static err_t pico_connected_cb(void *arg, struct tcp_pcb *pcb, err_t err);
#if LWIP_DNS
static void pico_dns_cb(const char *name, const ip_addr_t *addr, void *arg);
#endif
static err_t pico_accept_cb(void *arg, struct tcp_pcb *pcb, err_t err);
static err_t pico_waiting_recv_cb(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err);
static void pico_waiting_err_cb(void *arg, err_t err);
static int32_t pico_recv(void *ctx, uint8_t *buf, size_t max);
static int32_t pico_send(void *ctx, const uint8_t *buf, size_t len);
static int32_t pico_flush(void *ctx);

/*=======================================================================================
 * Public Functions
 *=======================================================================================*/

void otelnet_pico_init(otelnet_pico_conn_t *conn, uint8_t *ring, size_t ring_size) {
  if (conn != NULL) {
    (void)memset(conn, 0, sizeof(*conn));
    conn->ring = ring;
    conn->ring_size = (ring != NULL) ? ring_size : 0U;
    conn->state = PICO_STATE_IDLE;
  }
}

bool otelnet_pico_take(otelnet_pico_conn_t *conn, struct tcp_pcb *pcb) {
  bool taken = false;

  if (conn != NULL && pcb != NULL && !conn->open && conn->ring_size > 0U) {
    pico_setup(conn, pcb);
    conn->state = PICO_STATE_CONNECTED;
    taken = true;
  }

  return taken;
}

void otelnet_pico_attach(otelnet_pico_conn_t *conn, otelnet_t *t, otelnet_io_t *io) {
  if (conn != NULL && io != NULL) {
    conn->t = t;
    io->ctx = conn;
    io->recv = pico_recv;
    io->send = pico_send;
    io->flush = pico_flush; /* lwIP queues what tcp_write() takes until tcp_output() */
  }
}

int8_t otelnet_pico_connect(otelnet_pico_conn_t *conn, const char *host, uint16_t port,
                            uint32_t timeout_ms) {
  int8_t rc = OTELNET_ERR;

  if (conn != NULL && host != NULL && port != 0U && conn->ring_size > 0U) {
    cyw43_arch_lwip_begin();
    if (!conn->open) {
      conn->open = true;
      conn->pcb = NULL;
      conn->head = 0U;
      conn->count = 0U;
      conn->peer_closed = false;
      conn->host = host;
      conn->port = port;
      conn->start_ms = pico_now_ms();
      conn->timeout_ms = timeout_ms;
#if LWIP_DNS
      {
        err_t err;

        conn->state = PICO_STATE_RESOLVING;
        err = dns_gethostbyname(host, &conn->addr, pico_dns_cb, conn);
        if (err == ERR_OK) {
          pico_start_connect(conn); /* an address, or a name already known */
        } else if (err != ERR_INPROGRESS) {
          conn->state = PICO_STATE_FAILED;
        } else {
          /* pico_dns_cb() goes on. */
        }
      }
#else
      if (ipaddr_aton(host, &conn->addr) != 0) {
        pico_start_connect(conn);
      } else {
        conn->state = PICO_STATE_FAILED; /* a name, and no DNS */
      }
#endif
      if (conn->state == PICO_STATE_FAILED) {
        conn->open = false;
        conn->state = PICO_STATE_IDLE;
      } else {
        rc = OTELNET_OK;
      }
    }
    cyw43_arch_lwip_end();
  }

  return rc;
}

int32_t otelnet_pico_connect_poll(otelnet_pico_conn_t *conn) {
  int32_t rc = OTELNET_ERR;

  if (conn != NULL) {
    bool failed = false;

    cyw43_arch_lwip_begin();
    if (conn->state == PICO_STATE_CONNECTED) {
      rc = 1;
    } else if ((conn->state == PICO_STATE_RESOLVING) || (conn->state == PICO_STATE_CONNECTING)) {
      if ((uint32_t)(pico_now_ms() - conn->start_ms) >= conn->timeout_ms) {
        failed = true;
      } else {
        rc = 0;
      }
    } else {
      failed = conn->open; /* refused, reset or unreachable */
    }
    if (failed) {
      if (conn->pcb != NULL) {
        pico_detach(conn->pcb);
        tcp_abort(conn->pcb);
        conn->pcb = NULL;
      }
      conn->open = false;
      conn->state = PICO_STATE_IDLE;
    }
    cyw43_arch_lwip_end();
  }

  return rc;
}

void otelnet_pico_close(otelnet_pico_conn_t *conn) {
  if (conn != NULL) {
    if (conn->t != NULL) {
      otelnet_end(conn->t);
      conn->t = NULL;
    }
    cyw43_arch_lwip_begin();
    pico_drop_input(conn); /* first: input not taken would make tcp_close() reset */
    if (conn->pcb != NULL) {
      (void)pico_close_pcb(conn->pcb); /* nothing calls back into conn afterwards */
      conn->pcb = NULL;
    }
    conn->peer_closed = false;
    conn->open = false;
    conn->state = PICO_STATE_IDLE;
    conn->host = NULL;
    cyw43_arch_lwip_end();
  }
}

int8_t otelnet_pico_server_start(otelnet_pico_server_t *s, uint16_t port,
                                 otelnet_pico_conn_t *conn) {
  int8_t rc = OTELNET_ERR;

  if (s != NULL && conn != NULL && conn->ring_size > 0U) {
    struct tcp_pcb *pcb;

    s->listen_pcb = NULL;
    s->conn = conn;
    s->waiting = NULL;
    s->waiting_ms = 0U;
    s->probe_due = false;
    s->arrived = false;
    s->busy = NULL;
    s->busy_len = 0U;
    cyw43_arch_lwip_begin();
    pcb = tcp_new_ip_type(IPADDR_TYPE_ANY);
    if (pcb != NULL) {
      if (tcp_bind(pcb, IP_ANY_TYPE, port) == ERR_OK) {
        struct tcp_pcb *listen_pcb = tcp_listen_with_backlog(pcb, 1);

        if (listen_pcb != NULL) {
          /* tcp_listen() freed pcb. */
          tcp_arg(listen_pcb, s);
          tcp_accept(listen_pcb, pico_accept_cb);
          s->listen_pcb = listen_pcb;
          rc = OTELNET_OK;
        } else {
          (void)tcp_close(pcb); /* not freed by a failed tcp_listen() */
        }
      } else {
        (void)tcp_close(pcb);
      }
    }
    cyw43_arch_lwip_end();
  }

  return rc;
}

int32_t otelnet_pico_server_poll(otelnet_pico_server_t *s) {
  int32_t rc = OTELNET_PICO_NONE;

  if (s != NULL && s->conn != NULL) {
    bool probe = false;

    cyw43_arch_lwip_begin();
    if (s->arrived) {
      s->arrived = false;
      rc = OTELNET_PICO_CONNECTED;
    } else if (s->waiting != NULL) {
      if (!s->conn->open) {
        /* The session has ended: the waiting client takes it. Its callbacks become the
         * connection's, which then receives the input held back. */
        (void)otelnet_pico_take(s->conn, s->waiting);
        s->waiting = NULL;
        s->probe_due = false;
        rc = OTELNET_PICO_CONNECTED;
      } else if (s->probe_due) {
        s->probe_due = false;
        probe = true;
      } else if ((uint32_t)(pico_now_ms() - s->waiting_ms) >= OTELNET_PICO_TAKEOVER_MS) {
        /* The session's client didn't reset: it keeps the session. The waiting client gets
         * the busy text, which lwIP sends before the FIN. */
        if (s->busy != NULL && s->busy_len > 0U) {
          (void)tcp_write(s->waiting, s->busy,
                          (u16_t)((s->busy_len > PICO_U16_MAX) ? PICO_U16_MAX : s->busy_len),
                          TCP_WRITE_FLAG_COPY);
          (void)tcp_output(s->waiting);
        }
        (void)pico_close_pcb(s->waiting);
        s->waiting = NULL;
        rc = OTELNET_PICO_REFUSED;
      } else {
        /* Waiting for the probe's outcome. */
      }
    } else {
      /* Nothing new. */
    }
    cyw43_arch_lwip_end();
    if (probe && s->conn->t != NULL) {
      /* A flushed IAC NOP: a client that dropped the connection answers with a reset, which
       * ends its session. Outside the lock: the send takes it itself, and may wait. */
      (void)otelnet_send_command(s->conn->t, OTELNET_CMD_NOP);
    }
  }

  return rc;
}

void otelnet_pico_server_set_busy(otelnet_pico_server_t *s, const uint8_t *text, size_t len) {
  if (s != NULL) {
    cyw43_arch_lwip_begin();
    s->busy = text;
    s->busy_len = (text != NULL) ? len : 0U;
    cyw43_arch_lwip_end();
  }
}

bool otelnet_pico_peer_address(otelnet_pico_conn_t *conn, char *text, size_t size) {
  bool found = false;

  if (conn != NULL && text != NULL && size > 0U) {
    cyw43_arch_lwip_begin();
    if (conn->pcb != NULL) {
      found = (ipaddr_ntoa_r(&conn->pcb->remote_ip, text,
                             (int)((size > 0x7FFFU) ? 0x7FFFU : size)) != NULL);
    }
    cyw43_arch_lwip_end();
  }

  return found;
}

void otelnet_pico_server_stop(otelnet_pico_server_t *s) {
  if (s != NULL) {
    cyw43_arch_lwip_begin();
    if (s->listen_pcb != NULL) {
      tcp_arg(s->listen_pcb, NULL);
      tcp_accept(s->listen_pcb, NULL);
      (void)tcp_close(s->listen_pcb);
      s->listen_pcb = NULL;
    }
    if (s->waiting != NULL) {
      (void)pico_close_pcb(s->waiting);
      s->waiting = NULL;
    }
    s->probe_due = false;
    s->arrived = false;
    cyw43_arch_lwip_end();
  }
}

/*=======================================================================================
 * Private Functions
 *=======================================================================================*/

/** @brief Milliseconds since boot (wraps after about 49 days: compare differences). */
static uint32_t pico_now_ms(void) {
  return to_ms_since_boot(get_absolute_time());
}

/**
 * @brief Give @p pcb to @p conn: its callbacks, no Nagle delay, keepalive, an empty ring
 *        (lwIP lock held).
 */
static void pico_setup(otelnet_pico_conn_t *conn, struct tcp_pcb *pcb) {
  conn->pcb = pcb;
  conn->head = 0U;
  conn->count = 0U;
  conn->peer_closed = false;
  conn->open = true;
  tcp_arg(pcb, conn);
  tcp_recv(pcb, pico_recv_cb);
  tcp_err(pcb, pico_err_cb);
  tcp_nagle_disable(pcb);
  ip_set_option(pcb, SOF_KEEPALIVE);
  pcb->keep_idle = OTELNET_PICO_KEEPALIVE_IDLE_MS;
#if LWIP_TCP_KEEPALIVE
  pcb->keep_intvl = OTELNET_PICO_KEEPALIVE_INTERVAL_MS;
  pcb->keep_cnt = OTELNET_PICO_KEEPALIVE_COUNT;
#endif
}

/** @brief Nothing may call back for @p pcb any more (lwIP lock held). */
static void pico_detach(struct tcp_pcb *pcb) {
  tcp_arg(pcb, NULL);
  tcp_recv(pcb, NULL);
  tcp_err(pcb, NULL);
}

/**
 * @brief Close @p pcb with nothing calling back for it (lwIP lock held).
 * @return @c ERR_ABRT when it had to be aborted (an lwIP callback then returns it).
 */
static err_t pico_close_pcb(struct tcp_pcb *pcb) {
  err_t rc = ERR_OK;

  pico_detach(pcb);
  if (tcp_close(pcb) != ERR_OK) {
    tcp_abort(pcb); /* out of memory for the FIN: drop the connection instead */
    rc = ERR_ABRT;
  }

  return rc;
}

/** @brief Connect to the address now known (lwIP lock held). */
static void pico_start_connect(otelnet_pico_conn_t *conn) {
  struct tcp_pcb *pcb = tcp_new_ip_type(IP_GET_TYPE(&conn->addr));

  if (pcb == NULL) {
    conn->state = PICO_STATE_FAILED;
  } else {
    pico_setup(conn, pcb);
    conn->state = PICO_STATE_CONNECTING;
    if (tcp_connect(pcb, &conn->addr, conn->port, pico_connected_cb) != ERR_OK) {
      (void)pico_close_pcb(pcb);
      conn->pcb = NULL;
      conn->state = PICO_STATE_FAILED;
    }
  }
}

/** @brief Acknowledge @p len received bytes, which reopens the window (lwIP lock held). */
static void pico_recved(struct tcp_pcb *pcb, size_t len) {
  size_t left = len;

  while (left > 0U) {
    u16_t n = (u16_t)((left > PICO_U16_MAX) ? PICO_U16_MAX : left);

    tcp_recved(pcb, n);
    left -= n;
  }
}

/**
 * @brief Drop the input not taken: the ring's, the held packet's, and the packet lwIP kept
 *        back. While the connection is there it is acknowledged, so the window is fully open
 *        again: lwIP's tcp_close() resets a connection with input not taken, and drops the
 *        output still queued (lwIP lock held).
 */
static void pico_drop_input(otelnet_pico_conn_t *conn) {
  size_t pending = conn->count;

  if (conn->held != NULL) {
    pending += (size_t)conn->held->tot_len - conn->held_off;
    (void)pbuf_free(conn->held);
    conn->held = NULL;
    conn->held_off = 0U;
  }
  if (conn->pcb != NULL) {
    const struct pbuf *refused = conn->pcb->refused_data;

    if (refused != NULL) {
      /* A FIN it carries takes a place in the window too. */
      pending += (size_t)refused->tot_len +
                 (((refused->flags & PBUF_FLAG_TCP_FIN) != 0U) ? 1U : 0U);
      (void)tcp_shutdown(conn->pcb, 1, 0); /* frees it; the receive side closes anyway */
    }
    pico_recved(conn->pcb, pending);
  }
  conn->head = 0U;
  conn->count = 0U;
}

/**
 * @brief Move what fits of the held packet into the ring, and free the packet once all of it
 *        is in. It is held only while the ring is full (lwIP lock held).
 */
static void pico_ring_fill(otelnet_pico_conn_t *conn) {
  if (conn->held != NULL) {
    size_t tail = (conn->head + conn->count) % conn->ring_size;
    size_t room = conn->ring_size - conn->count;
    size_t left = (size_t)conn->held->tot_len - conn->held_off;
    size_t n = (left < room) ? left : room;
    size_t first = (n < (conn->ring_size - tail)) ? n : (conn->ring_size - tail);

    (void)pbuf_copy_partial(conn->held, &conn->ring[tail], (u16_t)first, conn->held_off);
    if (first < n) {
      /* The rest wraps around to the start of the ring. */
      (void)pbuf_copy_partial(conn->held, conn->ring, (u16_t)(n - first),
                              (u16_t)(conn->held_off + first));
    }
    conn->count += n;
    conn->held_off = (uint16_t)(conn->held_off + n);
    if (conn->held_off == conn->held->tot_len) {
      (void)pbuf_free(conn->held);
      conn->held = NULL;
      conn->held_off = 0U;
    }
  }
}

/** @brief Move up to @p max of the oldest bytes of the ring to @p dst. */
static size_t pico_ring_take(otelnet_pico_conn_t *conn, uint8_t *dst, size_t max) {
  size_t taken = (conn->count < max) ? conn->count : max;

  for (size_t i = 0U; i < taken; i++) {
    dst[i] = conn->ring[conn->head];
    conn->head = (conn->head + 1U) % conn->ring_size;
  }
  conn->count -= taken;

  return taken;
}

/* lwIP callbacks (lwIP context, lock held) -------------------------------------------*/

/**
 * @brief Received data: copied into the ring, and the packet buffers freed at once (their
 *        pool is shared with every received frame). A packet that doesn't fit is held, and
 *        moves in as the ring drains; while it is held, the next one is refused, and lwIP
 *        delivers it again later. The window reopens as the bytes are taken.
 */
static err_t pico_recv_cb(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
  otelnet_pico_conn_t *conn = (otelnet_pico_conn_t *)arg;
  err_t rc = ERR_OK;

  (void)err;
  if (conn == NULL) {
    /* Closed while data was in flight: discard it. */
    if (p != NULL) {
      tcp_recved(pcb, p->tot_len);
      (void)pbuf_free(p);
    }
  } else if (p == NULL) {
    /* The peer closed its side: reported once what it sent has been taken. */
    conn->peer_closed = true;
  } else if (conn->held != NULL) {
    /* The ring is full, and a packet already waits: refused, lwIP keeps it. */
    rc = ERR_MEM;
  } else {
    /* Taken (ERR_OK: the packet is the port's to free): what fits goes into the ring now. */
    conn->held = p;
    conn->held_off = 0U;
    pico_ring_fill(conn);
  }

  return rc;
}

/**
 * @brief The connection was reset or failed (a peer that stopped answering keepalive
 *        probes, a refused connect); lwIP has freed it already.
 */
static void pico_err_cb(void *arg, err_t err) {
  otelnet_pico_conn_t *conn = (otelnet_pico_conn_t *)arg;

  (void)err;
  if (conn != NULL) {
    conn->pcb = NULL;
    pico_drop_input(conn);
    if (conn->state != PICO_STATE_CONNECTED) {
      conn->state = PICO_STATE_FAILED;
    }
  }
}

/** @brief Connected as a client. */
static err_t pico_connected_cb(void *arg, struct tcp_pcb *pcb, err_t err) {
  otelnet_pico_conn_t *conn = (otelnet_pico_conn_t *)arg;

  (void)pcb;
  if (conn != NULL) {
    conn->state = (err == ERR_OK) ? PICO_STATE_CONNECTED : PICO_STATE_FAILED;
  }

  return ERR_OK;
}

#if LWIP_DNS
/**
 * @brief The name resolved (or not). An answer for an earlier connect, or for another name,
 *        is ignored: only the name being resolved now is used.
 */
static void pico_dns_cb(const char *name, const ip_addr_t *addr, void *arg) {
  otelnet_pico_conn_t *conn = (otelnet_pico_conn_t *)arg;

  if (conn != NULL && conn->state == PICO_STATE_RESOLVING && conn->host != NULL &&
      name != NULL && strcmp(name, conn->host) == 0) {
    if (addr != NULL) {
      conn->addr = *addr;
      pico_start_connect(conn);
    } else {
      conn->state = PICO_STATE_FAILED;
    }
  }
}
#endif

/** @brief A new client: it takes the free session, waits while the session's client is
 *         probed, or (when one already waits) is refused. */
static err_t pico_accept_cb(void *arg, struct tcp_pcb *pcb, err_t err) {
  otelnet_pico_server_t *s = (otelnet_pico_server_t *)arg;
  err_t rc = ERR_OK;

  if (err != ERR_OK || pcb == NULL || s == NULL) {
    rc = ERR_VAL;
  } else if (s->waiting == NULL && otelnet_pico_take(s->conn, pcb)) {
    s->arrived = true; /* otelnet_pico_server_poll() reports it */
  } else if (s->waiting == NULL) {
    /* Its callbacks are in place before lwIP can report anything for the connection. */
    tcp_arg(pcb, s);
    tcp_recv(pcb, pico_waiting_recv_cb);
    tcp_err(pcb, pico_waiting_err_cb);
    s->waiting = pcb;
    s->waiting_ms = pico_now_ms();
    s->probe_due = true;
  } else {
    /* A client already waits, and goes first. */
    tcp_abort(pcb);
    rc = ERR_ABRT;
  }

  return rc;
}

/**
 * @brief Input from the waiting client is refused, so lwIP keeps it and delivers it again
 *        later: once the client has the session, to its connection. A close ends the wait.
 */
static err_t pico_waiting_recv_cb(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
  otelnet_pico_server_t *s = (otelnet_pico_server_t *)arg;
  err_t rc = ERR_MEM;

  (void)err;
  if (p == NULL) {
    if (s != NULL) {
      s->waiting = NULL;
    }
    rc = pico_close_pcb(pcb);
  }

  return rc;
}

/** @brief The waiting client reset the connection; lwIP has freed it already. */
static void pico_waiting_err_cb(void *arg, err_t err) {
  otelnet_pico_server_t *s = (otelnet_pico_server_t *)arg;

  (void)err;
  if (s != NULL) {
    s->waiting = NULL;
  }
}

/* Connection I/O (otelnet_io_t, main loop) --------------------------------------------*/

/**
 * @brief Take the received bytes queued so far. Only the bytes taken reopen the receive
 *        window, so while the application is busy TCP holds the rest back.
 * @return Bytes taken, 0 when none are queued, or @c OTELNET_ERR when the connection was
 *         reset, or the peer closed it and everything it sent has been taken.
 */
static int32_t pico_recv(void *ctx, uint8_t *buf, size_t max) {
  otelnet_pico_conn_t *conn = (otelnet_pico_conn_t *)ctx;
  int32_t rc = 0;

  cyw43_arch_lwip_begin();
  if (conn->count > 0U) {
    size_t taken = pico_ring_take(conn, buf, (max > PICO_U16_MAX) ? PICO_U16_MAX : max);

    pico_ring_fill(conn); /* the held packet moves into the room made */
    if (conn->pcb != NULL) {
      tcp_recved(conn->pcb, (u16_t)taken);
    }
    rc = (int32_t)taken;
  } else if (conn->pcb == NULL || conn->peer_closed) {
    rc = OTELNET_ERR;
  } else {
    /* Nothing received yet. */
  }
  cyw43_arch_lwip_end();

  return rc;
}

/**
 * @brief Queue all of @p buf for sending, trying again while lwIP's send buffer is full,
 *        until @c OTELNET_PICO_SEND_DEADLINE_MS has passed since the call began. The lock is
 *        taken for each attempt and released between them: the acknowledgements that free
 *        room are taken in the background as it is released (with the poll architecture, by
 *        polling here). Bare metal: nothing else wants the processor, so nothing sleeps.
 * @return @p len, or @c OTELNET_ERR.
 */
static int32_t pico_send(void *ctx, const uint8_t *buf, size_t len) {
  otelnet_pico_conn_t *conn = (otelnet_pico_conn_t *)ctx;
  uint32_t start = pico_now_ms();
  size_t sent = 0U;
  bool ok = (len <= 0x7FFFFFFFU);

  while (ok && sent < len) {
    err_t err = ERR_MEM;
    u16_t chunk = 0U;

    cyw43_arch_lwip_begin();
    if (conn->pcb == NULL || conn->state != PICO_STATE_CONNECTED) {
      ok = false; /* reset, closed, or not connected */
    } else {
      size_t room = tcp_sndbuf(conn->pcb);
      size_t left = len - sent;
      size_t fits = (left < room) ? left : room;

      /* With LWIP_WND_SCALE the room can pass 64 KiB. */
      chunk = (u16_t)((fits > PICO_U16_MAX) ? PICO_U16_MAX : fits);
      if (chunk > 0U) {
        err = tcp_write(conn->pcb, &buf[sent], chunk, TCP_WRITE_FLAG_COPY);
      }
      if (err != ERR_OK) {
        /* Full: push out what is queued, so it can be acknowledged. */
        (void)tcp_output(conn->pcb);
      }
    }
    cyw43_arch_lwip_end();
    if (!ok) {
      /* The connection is gone. */
    } else if (err == ERR_OK) {
      sent += chunk;
    } else if (err == ERR_MEM &&
               (uint32_t)(pico_now_ms() - start) < OTELNET_PICO_SEND_DEADLINE_MS) {
      /* Full: try again at once, once the peer's acknowledgements have made room. In the
       * background, lwIP takes them as the lock is released; polled, it takes them here. */
#if defined(PICO_CYW43_ARCH_POLL) && PICO_CYW43_ARCH_POLL
      cyw43_arch_poll();
#endif
    } else {
      ok = false; /* the peer stopped reading, or another error */
    }
  }

  return ok ? (int32_t)len : OTELNET_ERR;
}

/**
 * @brief Hand the queued output to lwIP for sending now. An error from tcp_output() is not
 *        the connection's end: lwIP keeps the output queued and sends it on a later output
 *        (no route while the WiFi link is down, the driver or the pool short of buffers). A
 *        connection that has gone is reported by lwIP (@c pico_err_cb()).
 * @return 0, or @c OTELNET_ERR when the connection has gone.
 */
static int32_t pico_flush(void *ctx) {
  otelnet_pico_conn_t *conn = (otelnet_pico_conn_t *)ctx;
  int32_t rc = OTELNET_ERR;

  cyw43_arch_lwip_begin();
  if (conn->pcb != NULL) {
    (void)tcp_output(conn->pcb);
    rc = OTELNET_OK;
  }
  cyw43_arch_lwip_end();

  return rc;
}

/*################################### END OF FILE ######################################*/
