/**
 * @file example_idf.c
 * @brief What the ESP-IDF examples share (see example_idf.h).
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "esp_event.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "nvs_flash.h"

#include "example_idf.h"

/* Your network, in a file git ignores: copy wifi_credentials.example.h to wifi_credentials.h. */
#if defined(__has_include)
#if !__has_include("wifi_credentials.h")
#error "Copy main/wifi_credentials.example.h to main/wifi_credentials.h and set your network"
#endif
#endif
#include "wifi_credentials.h"

/** @brief Set once the station has an address. */
#define WIFI_GOT_IP BIT0

static EventGroupHandle_t s_wifi_events;

/** @brief WiFi and IP events: join, rejoin after a drop, note the address. */
static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
  (void)arg;
  if (base == WIFI_EVENT && (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED)) {
    xEventGroupClearBits(s_wifi_events, WIFI_GOT_IP);
    (void)esp_wifi_connect();
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    const ip_event_got_ip_t *got = (const ip_event_got_ip_t *)data;

    printf("Address " IPSTR "\n", IP2STR(&got->ip_info.ip));
    xEventGroupSetBits(s_wifi_events, WIFI_GOT_IP);
  } else {
    /* Not used. */
  }
}

bool example_idf_wifi_join(void) {
  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  wifi_config_t config;
  esp_err_t err = nvs_flash_init();

  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  ESP_ERROR_CHECK(err);
  s_wifi_events = xEventGroupCreate();
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  (void)esp_netif_create_default_wifi_sta();
  ESP_ERROR_CHECK(esp_wifi_init(&init));
  ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event,
                                                      NULL, NULL));
  ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event,
                                                      NULL, NULL));
  (void)memset(&config, 0, sizeof(config));
  (void)strncpy((char *)config.sta.ssid, WIFI_SSID, sizeof(config.sta.ssid) - 1U);
  (void)strncpy((char *)config.sta.password, WIFI_PASSWORD, sizeof(config.sta.password) - 1U);
  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &config));
  ESP_ERROR_CHECK(esp_wifi_start());
  printf("Joining the WiFi network ...\n");

  return (xEventGroupWaitBits(s_wifi_events, WIFI_GOT_IP, pdFALSE, pdTRUE,
                              pdMS_TO_TICKS(EXAMPLE_IDF_JOIN_TIMEOUT_MS)) &
          WIFI_GOT_IP) != 0U;
}

uint32_t example_idf_now_ms(void) {
  return (uint32_t)(esp_timer_get_time() / 1000);
}

bool example_idf_address(char *text, size_t size) {
  esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  esp_netif_ip_info_t info;
  bool found = false;

  if (text != NULL && size > 0U && netif != NULL && esp_netif_get_ip_info(netif, &info) == ESP_OK &&
      info.ip.addr != 0U) {
    (void)snprintf(text, size, IPSTR, IP2STR(&info.ip));
    found = true;
  }

  return found;
}

void example_idf_print(void *ctx, const char *line) {
  (void)ctx;
  printf("%s\n", line);
}
