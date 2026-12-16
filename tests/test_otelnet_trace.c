/**
 * @file test_otelnet_trace.c
 * @brief The tests of otelnet_proxy's decoder (tools/proxy/otelnet_trace.c): the lines it
 *        prints for data, commands, negotiations and subnegotiations, elements cut across
 *        feeds, unfinished ones at the end, and long ones. A tool of the C build: it has no
 *        Python twin.
 *
 * @copyright Copyright (c) 2026 thesourcebuild and Muhammad Hassaan Shah
 *
 * SPDX-License-Identifier: MIT
 */

#include <string.h>

#include "harness.h"
#include "otelnet_trace.h"

#define IAC  OTELNET_CMD_IAC
#define SB   OTELNET_CMD_SB
#define SE   OTELNET_CMD_SE
#define WILL OTELNET_CMD_WILL
#define DO   OTELNET_CMD_DO
#define DONT OTELNET_CMD_DONT

/*=======================================================================================
 * The lines printed
 *=======================================================================================*/

static char s_lines[4096];
static size_t s_lines_len;
static size_t s_line_count;
static size_t s_longest;

/** Each line, and a newline after it. */
static void collect(void *ctx, const char *line) {
  size_t len = strlen(line);

  (void)ctx;
  if (s_lines_len + len + 2U <= sizeof(s_lines)) {
    (void)memcpy(&s_lines[s_lines_len], line, len);
    s_lines_len += len;
    s_lines[s_lines_len++] = '\n';
    s_lines[s_lines_len] = '\0';
  }
  s_line_count++;
  if (len > s_longest) {
    s_longest = len;
  }
}

static void start(otelnet_trace_t *tr, const char *who) {
  s_lines[0] = '\0';
  s_lines_len = 0U;
  s_line_count = 0U;
  s_longest = 0U;
  otelnet_trace_init(tr, who, collect, NULL);
}

static void feed(otelnet_trace_t *tr, const uint8_t *buf, size_t len) {
  otelnet_trace_feed(tr, buf, len);
}

/** The same bytes one at a time. */
static void feed_bytewise(otelnet_trace_t *tr, const uint8_t *buf, size_t len) {
  for (size_t i = 0U; i < len; i++) {
    otelnet_trace_feed(tr, &buf[i], 1U);
  }
}

#define ASSERT_LINES(want)                                                                     \
  do {                                                                                         \
    if (strcmp(s_lines, (want)) != 0) {                                                        \
      fprintf(stderr, "  FAIL [%s] line %d:\n    want:\n%s    got:\n%s", h_cur_test,          \
              (int)__LINE__, (want), s_lines);                                                 \
      h_tests_fail++;                                                                          \
    }                                                                                          \
  } while (0)

/*=======================================================================================
 * Tests
 *=======================================================================================*/

static void test_trace_data_lines(void) {
  static const uint8_t line[] = {'l', 's', ' ', '-', 'l', '\r', '\n', 'p', 'w', 'd'};
  static const uint8_t odd[] = {'a', '"', '\\', 0x01U, '\t', IAC, IAC, 0x00U, 0x80U};
  otelnet_trace_t tr;

  TEST_START("trace_data_lines");
  start(&tr, "client");
  feed(&tr, line, sizeof(line));
  feed(&tr, odd, sizeof(odd));
  ASSERT_LINES("client: \"ls -l\\r\\n\"\n"
               "client: \"pwd\"\n"
               "client: \"a\\\"\\\\\\x01\\t\\xFF\\x00\\x80\"\n");
}

static void test_trace_commands_and_negotiations(void) {
  static const uint8_t raw[] = {IAC, WILL, OTELNET_OPT_NAWS, IAC, DO, OTELNET_OPT_ECHO,
                                IAC, OTELNET_CMD_NOP, 'x', IAC, OTELNET_CMD_AYT,
                                IAC, DONT, 200U, IAC, 100U, IAC, WILL, OTELNET_OPT_EXOPL};
  otelnet_trace_t tr;

  TEST_START("trace_commands_and_negotiations");
  start(&tr, "server");
  feed(&tr, raw, sizeof(raw));
  ASSERT_LINES("server: WILL NAWS\n"
               "server: DO ECHO\n"
               "server: NOP\n"
               "server: \"x\"\n"
               "server: AYT\n"
               "server: DONT 200\n"
               "server: IAC 100 (unassigned)\n"
               "server: WILL EXOPL\n");
  ASSERT(strcmp(otelnet_trace_option_name(OTELNET_OPT_NEW_ENVIRON), "NEW-ENVIRON") == 0);
  ASSERT(strcmp(otelnet_trace_option_name(OTELNET_OPT_COM_PORT), "COM-PORT") == 0);
  ASSERT(strcmp(otelnet_trace_option_name(OTELNET_OPT_GMCP), "GMCP") == 0);
  ASSERT(otelnet_trace_option_name(100U) == NULL);
}

static void test_trace_subnegotiations(void) {
  static const uint8_t raw[] = {
      IAC, SB, OTELNET_OPT_NAWS, 0x00U, 0x50U, 0x00U, 0x18U, IAC, SE,
      IAC, SB, OTELNET_OPT_NAWS, 0x00U, IAC, IAC, 0x00U, 0x18U, IAC, SE,
      IAC, SB, OTELNET_OPT_TTYPE, OTELNET_SB_IS, 'X', 'T', 'E', 'R', 'M', IAC, SE,
      IAC, SB, OTELNET_OPT_TTYPE, OTELNET_SB_SEND, IAC, SE,
      IAC, SB, OTELNET_OPT_NEW_ENVIRON, OTELNET_SB_IS, 0x00U, 'U', 'S', 'E', 'R', 0x01U, 'b',
      'o', 'b', IAC, SE,
      IAC, SB, OTELNET_OPT_NEW_ENVIRON, OTELNET_SB_INFO, IAC, SE,
      IAC, SB, OTELNET_OPT_TTYPE, OTELNET_SB_INFO, IAC, SE,
      IAC, SB, 200U, 0x01U, 0x02U, '"', IAC, SE,
      IAC, SB, IAC, SE};
  otelnet_trace_t tr;

  TEST_START("trace_subnegotiations");
  start(&tr, "client");
  feed(&tr, raw, sizeof(raw));
  ASSERT_LINES("client: SB NAWS 80x24\n"
               "client: SB NAWS 255x24\n"
               "client: SB TTYPE IS \"XTERM\"\n"
               "client: SB TTYPE SEND\n"
               "client: SB NEW-ENVIRON IS 00 \"USER\" 01 \"bob\"\n"
               "client: SB NEW-ENVIRON INFO\n"
               "client: SB TTYPE 02\n"
               "client: SB 200 01 02 \"\\\"\"\n"
               "client: SB (no option)\n");
}

static void test_trace_elements_cut_across_feeds(void) {
  static const uint8_t raw[] = {IAC, WILL, OTELNET_OPT_NAWS, IAC, SB, OTELNET_OPT_TTYPE,
                                OTELNET_SB_IS, 'V', 'T', IAC, SE, IAC, OTELNET_CMD_NOP};
  otelnet_trace_t tr;

  TEST_START("trace_elements_cut_across_feeds");
  start(&tr, "client");
  feed_bytewise(&tr, raw, sizeof(raw));
  ASSERT_LINES("client: WILL NAWS\n"
               "client: SB TTYPE IS \"VT\"\n"
               "client: NOP\n");
}

static void test_trace_unfinished_elements(void) {
  static const uint8_t cut[] = {IAC, SB, OTELNET_OPT_TTYPE, OTELNET_SB_IS, 'X', IAC,
                                OTELNET_CMD_NOP};
  static const uint8_t in_sb[] = {IAC, SB, OTELNET_OPT_TTYPE, OTELNET_SB_SEND, IAC};
  static const uint8_t in_verb[] = {IAC, DO};
  static const uint8_t in_iac[] = {'a', IAC};
  static const uint8_t data[] = {'b'};
  otelnet_trace_t tr;

  TEST_START("trace_unfinished_elements");
  start(&tr, "server");
  feed(&tr, cut, sizeof(cut));
  feed(&tr, in_sb, sizeof(in_sb));
  otelnet_trace_end(&tr);
  feed(&tr, in_verb, sizeof(in_verb));
  otelnet_trace_end(&tr);
  feed(&tr, in_iac, sizeof(in_iac));
  otelnet_trace_end(&tr);
  feed(&tr, data, sizeof(data)); /* a fresh start */
  otelnet_trace_end(&tr);
  ASSERT_LINES("server: SB TTYPE IS \"X\" (no IAC SE)\n"
               "server: NOP\n"
               "server: SB TTYPE SEND (ended before IAC SE)\n"
               "server: DO (ended before its option)\n"
               "server: \"a\"\n"
               "server: IAC (ended before its command)\n"
               "server: \"b\"\n");
}

static void test_trace_long_elements(void) {
  uint8_t raw[300];
  otelnet_trace_t tr;
  size_t n = 0U;

  TEST_START("trace_long_elements");
  /* A subnegotiation past what is kept: the start shown, the whole counted. */
  start(&tr, "client");
  raw[n++] = IAC;
  raw[n++] = SB;
  raw[n++] = OTELNET_OPT_TTYPE;
  raw[n++] = OTELNET_SB_IS;
  for (size_t i = 0U; i < 100U; i++) {
    raw[n++] = 'A';
  }
  raw[n++] = IAC;
  raw[n++] = SE;
  feed(&tr, raw, n);
  ASSERT_LINES("client: SB TTYPE IS \"AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA\""
               " ... (101 bytes)\n");
  /* Data longer than a line: cut into lines, each within the buffer, the bytes all there. */
  start(&tr, "client");
  (void)memset(raw, 0x01, sizeof(raw));
  feed(&tr, raw, sizeof(raw));
  ASSERT(s_line_count > 1U);
  ASSERT(s_longest < OTELNET_TRACE_LINE_MAX);
  {
    size_t escapes = 0U;

    for (const char *p = strstr(s_lines, "\\x01"); p != NULL; p = strstr(p + 1, "\\x01")) {
      escapes++;
    }
    ASSERT_EQ(escapes, sizeof(raw));
  }
}

/*=======================================================================================
 * Main
 *=======================================================================================*/

int main(void) {
  printf("\n--- otelnet_proxy's decoder ---\n");
  RUN(test_trace_data_lines);
  RUN(test_trace_commands_and_negotiations);
  RUN(test_trace_subnegotiations);
  RUN(test_trace_elements_cut_across_feeds);
  RUN(test_trace_unfinished_elements);
  RUN(test_trace_long_elements);

  printf("\n%d tests, %d failures\n", h_tests_run, h_tests_fail);
  return (h_tests_fail == 0) ? 0 : 1;
}
