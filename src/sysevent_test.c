/**
 * collectd - src/sysevent_test.c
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

#include "plugin.h"

/* Record the notifications sent by the plugin. */
static int test_notifications_num;
static int test_severity;
static char test_payload[4096];

static int test_dispatch_notification(notification_t const *n);
static int test_meta_add_string(notification_t *n, char const *name,
                                char const *value);

#define plugin_dispatch_notification test_dispatch_notification
#define plugin_notification_meta_add_string test_meta_add_string

#include "sysevent.c" /* sic */
#include "testing.h"

static int test_dispatch_notification(notification_t const *n) {
  test_notifications_num++;
  test_severity = n->severity;
  return 0;
}

static int test_meta_add_string(notification_t *n,
                                __attribute__((unused)) char const *name,
                                char const *value) {
  static notification_meta_t meta;

  sstrncpy(test_payload, value, sizeof(test_payload));
  meta.nm_value.nm_string = test_payload;
  n->meta = &meta;
  return 0;
}

/* Handle one message as if it had been received from rsyslog. */
static void handle_message(char const *message) {
  test_notifications_num = 0;
  test_payload[0] = '\0';

  sstrncpy(ring.buffer[ring.head], message, listen_buffer_size);
  ring.timestamp[ring.head] = TIME_T_TO_CDTIME_T(1000000000);
  ring.head = (ring.head + 1) % ring.maxLen;

  read_ring_buffer();
}

/* Every payload starts and ends with these fields. */
#define PAYLOAD(host, priority, fields)                                        \
  "{\"domain\":\"syslog\",\"eventId\":1,\"eventName\":\"host " host            \
  " rsyslog message\",\"lastEpochMicrosec\":1592987324125000,\"priority\":"    \
  "\"" priority "\",\"reportingEntityName\":\"collectd sysevent plugin\","     \
  "\"sequence\":0,\"sourceName\":\"syslog\",\"startEpochMicrosec\":"           \
  "1000000000000000,\"version\":1.0,\"syslogFields\":{\"eventSourceHost\":"    \
  "\"" host "\",\"eventSourceType\":\"host\",\"syslogFieldsVersion\":1.0,"     \
  "" fields "\"syslogTag\":\"NILVALUE\"}}"

DEF_TEST(receive) {
  struct {
    char const *title;
    char const *message;
    int want_severity;
    char const *want;
  } cases[] = {
      {
          .title = "all fields",
          .message = "{\"@timestamp\":\"2020-06-24T08:28:44Z\","
                     "\"@source_host\":\"web1\",\"@message\":\"disk full\","
                     "\"@fields\":{\"facility\":\"daemon\",\"severity\":"
                     "\"err\",\"severity-num\":\"3\",\"program\":\"cron\","
                     "\"processid\":\"42\"}}",
          .want_severity = NOTIF_FAILURE,
          .want = PAYLOAD("web1", "unknown",
                          "\"syslogMsg\":\"disk full\",\"syslogProc\":\"cron\","
                          "\"syslogSev\":\"err\","),
      },
      {
          .title = "warning",
          .message = "{\"@message\":\"m\",\"@fields\":{\"severity-num\":\"4\"}"
                     "}",
          .want_severity = NOTIF_OKAY,
          .want = PAYLOAD("example.com", "medium", "\"syslogMsg\":\"m\","),
      },
      {
          .title = "notice",
          .message = "{\"@message\":\"m\",\"@fields\":{\"severity-num\":\"5\"}"
                     "}",
          .want_severity = NOTIF_OKAY,
          .want = PAYLOAD("example.com", "normal", "\"syslogMsg\":\"m\","),
      },
      {
          .title = "debug",
          .message = "{\"@message\":\"m\",\"@fields\":{\"severity-num\":\"7\"}"
                     "}",
          .want_severity = NOTIF_OKAY,
          .want = PAYLOAD("example.com", "low", "\"syslogMsg\":\"m\","),
      },
      {
          .title = "escape sequences",
          .message = " {\"@message\": \"\\\"a\\\" \\\\ \\/ \\t \\u00e4 "
                     "\\ud83d\\ude00\"}\n",
          .want_severity = NOTIF_OKAY,
          .want = PAYLOAD("example.com", "unknown",
                          "\"syslogMsg\":\"\\\"a\\\" \\\\ / \\t \xc3\xa4 "
                          "\xf0\x9f\x98\x80\","),
      },
      {
          .title = "fields with an unexpected type are ignored",
          .message = "{\"@message\":42,\"@source_host\":null,\"@fields\":{"
                     "\"severity\":[],\"severity-num\":3,\"program\":{}}}",
          .want_severity = NOTIF_OKAY,
          .want = PAYLOAD("example.com", "unknown", ""),
      },
      {
          .title = "empty object",
          .message = "{}",
          .want_severity = NOTIF_OKAY,
          .want = PAYLOAD("example.com", "unknown", ""),
      },
      {
          .title = "plain text",
          .message = "a \"plain\" message",
          .want_severity = NOTIF_OKAY,
          .want = PAYLOAD("example.com", "unknown",
                          "\"syslogMsg\":\"a \\\"plain\\\" message\","),
      },
      {
          .title = "truncated JSON",
          .message = "{\"@message\":\"m\"",
          .want_severity = NOTIF_OKAY,
          .want = PAYLOAD("example.com", "unknown",
                          "\"syslogMsg\":\"{\\\"@message\\\":\\\"m\\\"\","),
      },
      {
          .title = "text after the JSON object",
          .message = "{\"@message\":\"m\"} trailing",
          .want_severity = NOTIF_OKAY,
          .want = PAYLOAD("example.com", "unknown",
                          "\"syslogMsg\":\"{\\\"@message\\\":\\\"m\\\"} "
                          "trailing\","),
      },
      /* Text that happens to be valid JSON is still text. */
      {
          .title = "a number",
          .message = "42",
          .want_severity = NOTIF_OKAY,
          .want = PAYLOAD("example.com", "unknown", "\"syslogMsg\":\"42\","),
      },
      {
          .title = "null",
          .message = "null",
          .want_severity = NOTIF_OKAY,
          .want = PAYLOAD("example.com", "unknown", "\"syslogMsg\":\"null\","),
      },
      {
          .title = "an array",
          .message = "[\"@message\"]",
          .want_severity = NOTIF_OKAY,
          .want = PAYLOAD("example.com", "unknown",
                          "\"syslogMsg\":\"[\\\"@message\\\"]\","),
      },
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].title);

    event_id = 0;
    handle_message(cases[i].message);

    EXPECT_EQ_INT(1, test_notifications_num);
    EXPECT_EQ_INT(cases[i].want_severity, test_severity);
    EXPECT_EQ_STR(cases[i].want, test_payload);
  }

  return 0;
}

DEF_TEST(regex_filter) {
  struct {
    char const *message;
    int want;
  } cases[] = {
      {"{\"@message\":\"disk full\"}", 1},
      {"{\"@message\":\"other\"}", 0},
      {"{\"@message\":\"other\",\"@source_host\":\"disk\"}", 0},
      {"{\"@source_host\":\"disk\"}", 0},
      {"disk full", 1},
      {"\"disk\"", 1},
      {"other", 0},
  };

  monitor_all_messages = 0;
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].message);
    handle_message(cases[i].message);
    EXPECT_EQ_INT(cases[i].want, test_notifications_num);
  }
  monitor_all_messages = 1;

  return 0;
}

int main(void) {
  extern cdtime_t cdtime_mock;
  cdtime_mock = MS_TO_CDTIME_T(1592987324125);
  hostname_set("example.com");

  char buffers[2][listen_buffer_size];
  ring = (circbuf_t){
      .maxLen = 2,
      .buffer = (char *[]){buffers[0], buffers[1]},
      .timestamp = (cdtime_t[2]){0},
  };

  ignorelist = ignorelist_create(/* invert = */ 1);
  ignorelist_add(ignorelist, "/disk/");

  RUN_TEST(receive);
  RUN_TEST(regex_filter);

  ignorelist_free(ignorelist);

  END_TEST;
}
