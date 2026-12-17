/**
 * @file example_pico.c
 * @brief What the Pico W examples share (see example_pico.h).
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>

#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "pico/cyw43_arch.h"
#include "pico/stdio_usb.h"
#include "pico/stdlib.h"

#include "example_pico.h"
#include "otelnet_pico_w.h"

/* Your network, in a file git ignores: copy wifi_credentials.example.h to wifi_credentials.h. */
#if defined(__has_include)
#if !__has_include("wifi_credentials.h")
#error "Copy wifi_credentials.example.h to wifi_credentials.h and set your network"
#endif
#endif
#include "wifi_credentials.h"

/** Wait @p ms with lwIP and the WiFi driver still running: polled here with the poll
 *  architecture (OTELNET_PICO_POLL()), in the background otherwise. */
static void example_pico_pause_ms(uint32_t ms) {
  absolute_time_t until = make_timeout_time_ms(ms);

  while (!time_reached(until)) {
    OTELNET_PICO_POLL();
    cyw43_arch_wait_for_work_until(until);
  }
}

/** What a link status means, for the join's log. */
static const char *example_pico_link_name(int status) {
  const char *name = "unknown";

  switch (status) {
  case CYW43_LINK_DOWN:
    name = "not joined";
    break;
  case CYW43_LINK_JOIN:
    name = "joining";
    break;
  case CYW43_LINK_NOIP:
    name = "joined, waiting for an address (DHCP)";
    break;
  case CYW43_LINK_UP:
    name = "joined, with an address";
    break;
  case CYW43_LINK_FAIL:
    name = "the network refused the connection";
    break;
  case CYW43_LINK_NONET:
    name = "the network was not found";
    break;
  case CYW43_LINK_BADAUTH:
    name = "the network refused the password";
    break;
  default:
    break;
  }

  return name;
}

bool example_pico_wifi_join(void) {
  uint32_t start;
  uint32_t elapsed = 0U;
  int status = CYW43_LINK_DOWN;
  int shown = CYW43_LINK_DOWN;
  bool asked = false;
  bool joined = false;

  stdio_init_all();
  start = example_pico_now_ms();
  while (!stdio_usb_connected() &&
         (uint32_t)(example_pico_now_ms() - start) < EXAMPLE_PICO_USB_WAIT_MS) {
    /* Waiting for a USB serial monitor, so the first lines are seen. */
  }
  if (cyw43_arch_init() != 0) {
    printf("The WiFi chip did not start\n");
  } else {
    cyw43_arch_enable_sta_mode();
    printf("Joining the WiFi network ...\n");
    /* The join runs in lwIP and the WiFi driver (polled here, or in the background); this
     * loop follows its status and logs each change. A router may refuse one attempt and
     * take the next, so a refusal or a network not found is tried again, a pause apart,
     * until EXAMPLE_PICO_JOIN_TIMEOUT_MS. */
    start = example_pico_now_ms();
    asked = (cyw43_arch_wifi_connect_async(WIFI_SSID, WIFI_PASSWORD,
                                           CYW43_AUTH_WPA2_AES_PSK) == 0);
    while (asked && !joined && elapsed < EXAMPLE_PICO_JOIN_TIMEOUT_MS) {
      OTELNET_PICO_POLL();
      status = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
      elapsed = (uint32_t)(example_pico_now_ms() - start);
      if (status != shown) {
        printf("  %u.%u s: %s\n", (unsigned)(elapsed / 1000U),
               (unsigned)((elapsed % 1000U) / 100U), example_pico_link_name(status));
        shown = status;
      }
      if (status == CYW43_LINK_UP) {
        joined = true;
      } else if (status == CYW43_LINK_FAIL || status == CYW43_LINK_NONET ||
                 status == CYW43_LINK_BADAUTH) {
        if (elapsed + EXAMPLE_PICO_JOIN_RETRY_MS < EXAMPLE_PICO_JOIN_TIMEOUT_MS) {
          example_pico_pause_ms(EXAMPLE_PICO_JOIN_RETRY_MS);
          asked = (cyw43_arch_wifi_connect_async(WIFI_SSID, WIFI_PASSWORD,
                                                 CYW43_AUTH_WPA2_AES_PSK) == 0);
          shown = CYW43_LINK_DOWN; /* the next attempt's first status is shown */
        } else {
          elapsed = EXAMPLE_PICO_JOIN_TIMEOUT_MS; /* no time left for another */
        }
      } else {
        /* Joining, or waiting for an address: until there is work, or a moment passed. */
        cyw43_arch_wait_for_work_until(make_timeout_time_ms(100U));
      }
    }
    if (joined) {
      printf("Address %s\n", ip4addr_ntoa(netif_ip4_addr(netif_list)));
    } else if (!asked) {
      printf("The WiFi driver refused the join\n");
    } else if (status == CYW43_LINK_FAIL || status == CYW43_LINK_NONET ||
               status == CYW43_LINK_BADAUTH) {
      printf("Not joined: %s\n", example_pico_link_name(status));
    } else {
      printf("Not joined in %u s: %s\n", EXAMPLE_PICO_JOIN_TIMEOUT_MS / 1000U,
             example_pico_link_name(status));
    }
  }

  return joined;
}

bool example_pico_address(char *text, size_t size) {
  bool found = false;

  if (text != NULL && size > 0U) {
    cyw43_arch_lwip_begin();
    if (netif_list != NULL && !ip4_addr_isany(netif_ip4_addr(netif_list))) {
      found = (ip4addr_ntoa_r(netif_ip4_addr(netif_list), text,
                              (int)((size > 0x7FFFU) ? 0x7FFFU : size)) != NULL);
    }
    cyw43_arch_lwip_end();
  }

  return found;
}

uint32_t example_pico_now_ms(void) {
  return to_ms_since_boot(get_absolute_time());
}

void example_pico_print(void *ctx, const char *line) {
  (void)ctx;
  printf("%s\n", line);
}
