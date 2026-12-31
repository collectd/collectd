/**
 * collectd - src/log_logstash_test.c
 * Copyright (C) 2026       Bernd Zeimetz
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 **/

#include "collectd.h"

#include "log_logstash.c" /* sic */
#include "testing.h"

/* These functions are not part of libplugin_mock. */
int parse_log_severity(__attribute__((unused)) char const *severity) {
  return -1;
}

int plugin_register_log(__attribute__((unused)) char const *name,
                        __attribute__((unused)) plugin_log_cb callback,
                        __attribute__((unused)) user_data_t const *user_data) {
  return 0;
}

/* Returns the content of the log file and empties it. */
static char const *test_read_log(char *buffer, size_t buffer_size) {
  buffer[0] = '\0';

  FILE *fh = fopen(log_file, "r+");
  if (fh == NULL)
    return buffer;

  size_t len = fread(buffer, 1, buffer_size - 1, fh);
  buffer[len] = '\0';
  if (ftruncate(fileno(fh), 0) != 0)
    printf("ftruncate failed\n");
  fclose(fh);
  return buffer;
}

DEF_TEST(log) {
  struct {
    int severity;
    char const *message;
    char const *want;
  } cases[] = {
      {LOG_ERR, "plain",
       "{\"message\":\"plain\",\"level\":\"error\",\"@timestamp\":"
       "\"2020-06-24T08:28:44Z\"}\n"},
      {LOG_WARNING, "\"quoted\" C:\\path /path",
       "{\"message\":\"\\\"quoted\\\" C:\\\\path /path\",\"level\":\"warning\","
       "\"@timestamp\":\"2020-06-24T08:28:44Z\"}\n"},
      {LOG_NOTICE, "one\ntwo\tthree\r\x1b[0m",
       "{\"message\":\"one\\ntwo\\tthree\\r\\u001B[0m\",\"level\":\"notice\","
       "\"@timestamp\":\"2020-06-24T08:28:44Z\"}\n"},
      {LOG_INFO, "",
       "{\"message\":\"\",\"level\":\"info\",\"@timestamp\":"
       "\"2020-06-24T08:28:44Z\"}\n"},
      {LOG_DEBUG, "gr\xc3\xbc\xc3\x9f",
       "{\"message\":\"gr\xc3\xbc\xc3\x9f\",\"level\":\"debug\","
       "\"@timestamp\":\"2020-06-24T08:28:44Z\"}\n"},
      {LOG_ERR - 1, "other level",
       "{\"message\":\"other level\",\"level\":\"unknown\",\"@timestamp\":"
       "\"2020-06-24T08:28:44Z\"}\n"},
  };

  log_level = LOG_DEBUG;
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    log_logstash_log(cases[i].severity, cases[i].message, NULL);

    char buffer[1024];
    EXPECT_EQ_STR(cases[i].want, test_read_log(buffer, sizeof(buffer)));
  }

  log_level = LOG_INFO;
  log_logstash_log(LOG_DEBUG, "not logged", NULL);
  char buffer[1024];
  EXPECT_EQ_STR("", test_read_log(buffer, sizeof(buffer)));

  return 0;
}

DEF_TEST(notification) {
  struct {
    notification_t n;
    char const *want;
  } cases[] = {
      {
          .n = {.severity = NOTIF_FAILURE},
          .want = "{\"message\":\"notification without a message\","
                  "\"severity\":\"failure\",\"level\":\"info\",\"@timestamp\":"
                  "\"2020-06-24T08:28:44Z\"}\n",
      },
      {
          .n = {.severity = NOTIF_WARNING,
                .time = TIME_T_TO_CDTIME_T(1000000000),
                .message = "a \"message\"",
                .host = "example.com",
                .plugin = "unit",
                .plugin_instance = "test",
                .type = "gauge",
                .type_instance = "a\\b"},
          .want = "{\"message\":\"a \\\"message\\\"\",\"host\":\"example.com\","
                  "\"plugin\":\"unit\",\"plugin_instance\":\"test\",\"type\":"
                  "\"gauge\",\"type_instance\":\"a\\\\b\",\"severity\":"
                  "\"warning\",\"level\":\"info\",\"@timestamp\":"
                  "\"2001-09-09T01:46:40Z\"}\n",
      },
      {
          .n = {.severity = NOTIF_OKAY, .message = "m", .type = "gauge"},
          .want = "{\"message\":\"m\",\"type\":\"gauge\",\"severity\":\"ok\","
                  "\"level\":\"info\",\"@timestamp\":\"2020-06-24T08:28:44Z\"}"
                  "\n",
      },
      {
          .n = {.severity = 42, .message = "m"},
          .want = "{\"message\":\"m\",\"severity\":\"unknown\",\"level\":"
                  "\"info\",\"@timestamp\":\"2020-06-24T08:28:44Z\"}\n",
      },
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    CHECK_ZERO(log_logstash_notification(&cases[i].n, NULL));

    char buffer[1024];
    EXPECT_EQ_STR(cases[i].want, test_read_log(buffer, sizeof(buffer)));
  }

  return 0;
}

int main(void) {
  extern cdtime_t cdtime_mock;
  cdtime_mock = TIME_T_TO_CDTIME_T(1592987324);

  char path[] = "/tmp/collectd_log_logstash_test.XXXXXX";
  int fd = mkstemp(path);
  if (fd < 0)
    return 1;
  close(fd);
  log_logstash_config("File", path);

  RUN_TEST(log);
  RUN_TEST(notification);

  unlink(path);
  sfree(log_file);

  END_TEST;
}
