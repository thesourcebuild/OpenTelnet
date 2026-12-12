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

/* Your network, in a file git ignores: copy wifi_credentials.example.h to wifi_credentials.h. */
#if defined(__has_include)
#if !__has_include("wifi_credentials.h")
#error "Copy wifi_credentials.example.h to wifi_credentials.h and set your network"
#endif
#endif
#include "wifi_credentials.h"

bool example_pico_wifi_join(void) {
  uint32_t start;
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
    joined = (cyw43_arch_wifi_connect_timeout_ms(WIFI_SSID, WIFI_PASSWORD, CYW43_AUTH_WPA2_AES_PSK,
                                                 EXAMPLE_PICO_JOIN_TIMEOUT_MS) == 0);
    if (joined) {
      printf("Address %s\n", ip4addr_ntoa(netif_ip4_addr(netif_list)));
    }
  }

  return joined;
}

uint32_t example_pico_now_ms(void) {
  return to_ms_since_boot(get_absolute_time());
}

void example_pico_print(void *ctx, const char *line) {
  (void)ctx;
  printf("%s\n", line);
}
