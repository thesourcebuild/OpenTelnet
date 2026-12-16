/**
 * @file fuzz_replay.c
 * @brief The fuzz target without libFuzzer, for ctest on every build and compiler: the
 *        seeds from the test vectors (tests/fuzz/gen_seeds.py), then FUZZ_RANDOM inputs from
 *        a fixed seed, through LLVMFuzzerTestOneInput (fuzz_decoder.c), under the sanitizers
 *        when the build has them. Files given on the command line run first: an input
 *        libFuzzer saved, to see it fail again under a debugger.
 *
 * Usage: test_otelnet_fuzz [input file]...
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#if defined(_MSC_VER)
/* fopen() and fread() are what the replay means to use */
#define _CRT_SECURE_NO_WARNINGS
#endif

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "otelnet_fuzz_seeds.h"

#define FUZZ_RANDOM     3000U  /**< Random inputs after the seeds. */
#define FUZZ_RANDOM_MAX 700U   /**< The longest random input. */
#define FUZZ_FILE_MAX   65536U /**< The longest input file read. */
#define FUZZ_CONFIG     5U     /**< fuzz_decoder.c's configuration bytes. */

/** @brief The target (fuzz_decoder.c). */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static uint32_t s_rand = 2463534242U;

/** @brief xorshift32: the same inputs on every run. */
static uint32_t next_rand(void) {
  s_rand ^= s_rand << 13;
  s_rand ^= s_rand >> 17;
  s_rand ^= s_rand << 5;
  return s_rand;
}

/** @brief A byte as a peer's stream has them: IAC, commands and option codes often. */
static uint8_t random_byte(void) {
  static const uint8_t codes[] = {0U,  1U,  3U,  5U,  6U,  24U, 25U, 31U, 32U,
                                  33U, 34U, 35U, 36U, 39U, 42U, 44U, 200U};
  uint32_t k = next_rand() % 8U;
  uint8_t b;

  if (k == 0U) {
    b = 0xFFU;
  } else if (k == 1U) {
    b = (uint8_t)(236U + (next_rand() % 20U));
  } else if (k == 2U) {
    b = codes[next_rand() % (uint32_t)sizeof(codes)];
  } else if (k == 3U) {
    b = (uint8_t)(next_rand() % 8U);
  } else {
    b = (uint8_t)next_rand();
  }

  return b;
}

/** @brief One input file through the target; 0, or 1 when it can't be read. */
static int run_file(const char *path) {
  static uint8_t data[FUZZ_FILE_MAX];
  FILE *f = fopen(path, "rb");
  int status = 1;

  if (f == NULL) {
    fprintf(stderr, "can't open %s\n", path);
  } else {
    size_t len = fread(data, 1U, sizeof(data), f);

    (void)fclose(f);
    printf("%s: %u bytes\n", path, (unsigned)len);
    (void)LLVMFuzzerTestOneInput(data, len);
    status = 0;
  }

  return status;
}

int main(int argc, char **argv) {
  static uint8_t input[FUZZ_RANDOM_MAX];
  size_t seed_count = sizeof(fuzz_seeds) / sizeof(fuzz_seeds[0]);
  int status = 0;

  for (int i = 1; i < argc; i++) {
    status |= run_file(argv[i]);
  }
  for (size_t i = 0U; i < seed_count; i++) {
    (void)LLVMFuzzerTestOneInput(fuzz_seeds[i].data, fuzz_seeds[i].len);
  }
  for (uint32_t r = 0U; r < FUZZ_RANDOM; r++) {
    size_t len = next_rand() % FUZZ_RANDOM_MAX;

    for (size_t i = 0U; i < len; i++) {
      input[i] = (i < FUZZ_CONFIG) ? (uint8_t)next_rand() : random_byte();
    }
    (void)LLVMFuzzerTestOneInput(input, len);
  }
  printf("fuzz replay: %u seeds and %u random inputs, no finding\n", (unsigned)seed_count,
         (unsigned)FUZZ_RANDOM);

  return status;
}
