/**
 * @file example_comport.c
 * @brief The examples' COM-PORT access server (see example_comport.h).
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "example_comport.h"

static bool comport_memory_apply(void *ctx, const example_port_settings_t *want);
static bool comport_same(const example_port_settings_t *a, const example_port_settings_t *b);
static void comport_set(example_comport_t *cp, const example_port_settings_t *want);
static uint32_t comport_control(example_comport_t *cp, uint8_t value);

void example_comport_init(example_comport_t *cp, const example_port_t *port,
                          const example_port_settings_t *initial, const char *signature) {
  if (cp != NULL && port != NULL && initial != NULL) {
    cp->port = *port;
    cp->now = *initial;
    cp->signature = signature;
    cp->suspended = false;
  }
}

void example_comport_event(example_comport_t *cp, otelnet_t *t, const otelnet_event_t *ev) {
  if (cp != NULL && t != NULL && ev != NULL && ev->type == OTELNET_EV_COMPORT) {
    example_port_settings_t want = cp->now;
    uint32_t value = ev->comport.value;
    uint32_t answer = 0U;
    bool answers = true;

    switch (ev->comport.command) {
    case OTELNET_CPC_SET_BAUDRATE:
      if (!ev->comport.query) {
        want.baud = value;
        comport_set(cp, &want);
      }
      answer = cp->now.baud;
      break;
    case OTELNET_CPC_SET_DATASIZE:
      if (!ev->comport.query) {
        want.datasize = (uint8_t)value;
        comport_set(cp, &want);
      }
      answer = cp->now.datasize;
      break;
    case OTELNET_CPC_SET_PARITY:
      if (!ev->comport.query) {
        want.parity = (uint8_t)value;
        comport_set(cp, &want);
      }
      answer = cp->now.parity;
      break;
    case OTELNET_CPC_SET_STOPSIZE:
      if (!ev->comport.query) {
        want.stopsize = (uint8_t)value;
        comport_set(cp, &want);
      }
      answer = cp->now.stopsize;
      break;
    case OTELNET_CPC_SET_CONTROL:
      answer = comport_control(cp, (uint8_t)value);
      break;
    case OTELNET_CPC_SET_LINESTATE_MASK:
    case OTELNET_CPC_SET_MODEMSTATE_MASK:
      answer = value; /* confirming it makes it the mask otelnet_comport_notify() applies */
      break;
    case OTELNET_CPC_PURGE_DATA:
      if (cp->port.purge != NULL) {
        cp->port.purge(cp->port.ctx, (uint8_t)value);
      }
      answer = value;
      break;
    case OTELNET_CPC_FLOWCONTROL_SUSPEND:
      cp->suspended = true;
      answers = false;
      break;
    case OTELNET_CPC_FLOWCONTROL_RESUME:
      cp->suspended = false;
      answers = false;
      break;
    case OTELNET_CPC_SIGNATURE:
      /* An empty one asks for ours; the client's own is only logged. */
      if (ev->comport.text.len == 0U && cp->signature != NULL) {
        (void)otelnet_comport_signature(t, (const uint8_t *)cp->signature, strlen(cp->signature));
      }
      answers = false;
      break;
    default:
      answers = false; /* not a client's command */
      break;
    }
    if (answers) {
      (void)otelnet_comport_confirm(t, ev->comport.command, answer);
    }
  }
}

example_port_t example_comport_memory(void) {
  example_port_t port;

  port.apply = comport_memory_apply;
  port.purge = NULL;
  port.ctx = NULL;

  return port;
}

void example_comport_describe(const example_port_settings_t *s, char *text, size_t size) {
  if (s != NULL && text != NULL && size > 0U) {
    char parity = (s->parity == OTELNET_CPC_PARITY_ODD)     ? 'O'
                  : (s->parity == OTELNET_CPC_PARITY_EVEN)  ? 'E'
                  : (s->parity == OTELNET_CPC_PARITY_MARK)  ? 'M'
                  : (s->parity == OTELNET_CPC_PARITY_SPACE) ? 'S'
                                                            : 'N';
    const char *stop = (s->stopsize == OTELNET_CPC_STOPSIZE_2)     ? "2"
                       : (s->stopsize == OTELNET_CPC_STOPSIZE_1_5) ? "1.5"
                                                                   : "1";
    const char *flow = (s->flow == OTELNET_CPC_CONTROL_FLOW_XONXOFF)    ? ", XON/XOFF"
                       : (s->flow == OTELNET_CPC_CONTROL_FLOW_HARDWARE) ? ", hardware flow control"
                                                                        : "";

    (void)snprintf(text, size, "%lu %u%c%s%s", (unsigned long)s->baud, (unsigned)s->datasize,
                   parity, stop, flow);
  }
}

example_port_settings_t example_comport_defaults(void) {
  example_port_settings_t s;

  s.baud = 115200U;
  s.datasize = 8U;
  s.parity = OTELNET_CPC_PARITY_NONE;
  s.stopsize = OTELNET_CPC_STOPSIZE_1;
  s.flow = OTELNET_CPC_CONTROL_FLOW_NONE;
  s.dtr = true;
  s.rts = true;
  s.brk = false;

  return s;
}

/** @brief The memory port: every setting is taken. */
static bool comport_memory_apply(void *ctx, const example_port_settings_t *want) {
  (void)ctx;
  (void)want;

  return true;
}

static bool comport_same(const example_port_settings_t *a, const example_port_settings_t *b) {
  return (a->baud == b->baud) && (a->datasize == b->datasize) && (a->parity == b->parity) &&
         (a->stopsize == b->stopsize) && (a->flow == b->flow) && (a->dtr == b->dtr) &&
         (a->rts == b->rts) && (a->brk == b->brk);
}

/** @brief Apply @p want when it differs from the port's settings and the port takes it. */
static void comport_set(example_comport_t *cp, const example_port_settings_t *want) {
  if (!comport_same(&cp->now, want) && cp->port.apply(cp->port.ctx, want)) {
    cp->now = *want;
  }
}

/**
 * @brief SET-CONTROL: flow control, break, DTR, RTS. A request value (0, 4, 7, 10, 13) only
 *        asks; flow control the port doesn't have (DCD, DTR, DSR) is answered with its own.
 * @return The answer: the setting now in use, in the group @p value belongs to.
 */
static uint32_t comport_control(example_comport_t *cp, uint8_t value) {
  example_port_settings_t want = cp->now;
  uint32_t answer;

  switch (value) {
  case OTELNET_CPC_CONTROL_FLOW_NONE:
  case OTELNET_CPC_CONTROL_FLOW_XONXOFF:
  case OTELNET_CPC_CONTROL_FLOW_HARDWARE:
    want.flow = value;
    break;
  case OTELNET_CPC_CONTROL_INFLOW_NONE:
    want.flow = OTELNET_CPC_CONTROL_FLOW_NONE;
    break;
  case OTELNET_CPC_CONTROL_INFLOW_XONXOFF:
    want.flow = OTELNET_CPC_CONTROL_FLOW_XONXOFF;
    break;
  case OTELNET_CPC_CONTROL_INFLOW_HARDWARE:
    want.flow = OTELNET_CPC_CONTROL_FLOW_HARDWARE;
    break;
  case OTELNET_CPC_CONTROL_BREAK_ON:
  case OTELNET_CPC_CONTROL_BREAK_OFF:
    want.brk = (value == OTELNET_CPC_CONTROL_BREAK_ON);
    break;
  case OTELNET_CPC_CONTROL_DTR_ON:
  case OTELNET_CPC_CONTROL_DTR_OFF:
    want.dtr = (value == OTELNET_CPC_CONTROL_DTR_ON);
    break;
  case OTELNET_CPC_CONTROL_RTS_ON:
  case OTELNET_CPC_CONTROL_RTS_OFF:
    want.rts = (value == OTELNET_CPC_CONTROL_RTS_ON);
    break;
  default:
    break; /* a request, or flow control the port doesn't have */
  }
  comport_set(cp, &want);

  if (value <= OTELNET_CPC_CONTROL_FLOW_HARDWARE || value == OTELNET_CPC_CONTROL_FLOW_DCD ||
      value == OTELNET_CPC_CONTROL_FLOW_DSR) {
    answer = cp->now.flow;
  } else if (value <= OTELNET_CPC_CONTROL_BREAK_OFF) {
    answer = cp->now.brk ? OTELNET_CPC_CONTROL_BREAK_ON : OTELNET_CPC_CONTROL_BREAK_OFF;
  } else if (value <= OTELNET_CPC_CONTROL_DTR_OFF) {
    answer = cp->now.dtr ? OTELNET_CPC_CONTROL_DTR_ON : OTELNET_CPC_CONTROL_DTR_OFF;
  } else if (value <= OTELNET_CPC_CONTROL_RTS_OFF) {
    answer = cp->now.rts ? OTELNET_CPC_CONTROL_RTS_ON : OTELNET_CPC_CONTROL_RTS_OFF;
  } else if (cp->now.flow == OTELNET_CPC_CONTROL_FLOW_XONXOFF) {
    answer = OTELNET_CPC_CONTROL_INFLOW_XONXOFF; /* inbound flow control: 13..16, 18 */
  } else if (cp->now.flow == OTELNET_CPC_CONTROL_FLOW_HARDWARE) {
    answer = OTELNET_CPC_CONTROL_INFLOW_HARDWARE;
  } else {
    answer = OTELNET_CPC_CONTROL_INFLOW_NONE;
  }

  return answer;
}
