/**
 * @file example_desktop.c
 * @brief What the desktop examples share (see example_desktop.h).
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L /* clock_gettime() in a strict C99 build */
#endif

#include <stdio.h>

#include "example_desktop.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <time.h>
#endif

uint32_t example_desktop_now_ms(void) {
#if defined(_WIN32)
  uint32_t now = (uint32_t)GetTickCount64();
#else
  struct timespec ts;
  uint32_t now;

  (void)clock_gettime(CLOCK_MONOTONIC, &ts);
  now = (uint32_t)(((uint64_t)ts.tv_sec * 1000U) + ((uint64_t)ts.tv_nsec / 1000000U));
#endif

  return now;
}

void example_desktop_print(void *ctx, const char *line) {
  (void)ctx;
  (void)printf("%s\n", line);
  (void)fflush(stdout); /* at once, also when the output is redirected */
}

bool example_desktop_port(const char *text, uint16_t *port) {
  uint32_t n = 0U;
  bool ok = (text != NULL) && (text[0] != '\0');

  for (size_t i = 0U; ok && text[i] != '\0'; i++) {
    ok = (text[i] >= '0') && (text[i] <= '9') && (i < 5U);
    n = (n * 10U) + (uint32_t)(uint8_t)(text[i] - '0');
  }
  ok = ok && (n >= 1U) && (n <= 65535U);
  if (ok) {
    *port = (uint16_t)n;
  }

  return ok;
}
