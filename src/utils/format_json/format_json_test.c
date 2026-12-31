/**
 * collectd - src/utils_format_json_test.c
 * Copyright (C) 2015       Florian octo Forster
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 *
 * Authors:
 *   Florian octo Forster <octo at collectd.org>
 */

/* Workaround for Solaris 10 defining label_t
 * Issue #1301
 */

#include "config.h"
#if KERNEL_SOLARIS
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200112L
#endif
#undef __EXTENSIONS__
#endif

#include "collectd.h"

#include "testing.h"
#include "utils/common/common.h" /* for STATIC_ARRAY_SIZE */
#include "utils/format_json/format_json.h"

DEF_TEST(notification) {
  struct {
    char const *title;
    notification_t n;
    char const *want;
  } cases[] = {
      {
          .title = "all fields",
          .n =
              {
                  .severity = NOTIF_FAILURE,
                  .time = 1555083754651779072ULL,
                  .message = "a \"message\"\n",
                  .host = "example.com",
                  .plugin = "cpu",
                  .plugin_instance = "0",
                  .type = "percent",
                  .type_instance = "wait",
              },
          .want = "[{\"labels\":{\"alertname\":\"collectd_cpu_percent\","
                  "\"instance\":\"example.com\",\"cpu\":\"0\",\"type\":"
                  "\"wait\",\"service\":\"collectd\"},"
                  "\"annotations\":{\"severity\":\"FAILURE\",\"summary\":\"a "
                  "\\\"message\\\"\\n\"},"
                  "\"startsAt\":\"2015-11-23T13:16:46.125000000Z\"}]",
      },
      {
          .title = "plugin and type are identical",
          .n =
              {
                  .severity = NOTIF_WARNING,
                  .time = 1555083754651779072ULL,
                  .host = "example.com",
                  .plugin = "load",
                  .type = "load",
              },
          .want = "[{\"labels\":{\"alertname\":\"collectd_load\",\"instance\":"
                  "\"example.com\",\"service\":"
                  "\"collectd\"},\"annotations\":{\"severity\":\"WARNING\","
                  "\"summary\":\"\"},"
                  "\"startsAt\":\"2015-11-23T13:16:46.125000000Z\"}]",
      },
      {
          .title = "meta data",
          .n =
              {
                  .severity = NOTIF_OKAY,
                  .time = 1555083754651779072ULL,
                  .message = "m",
                  .host = "h",
                  .plugin = "p",
                  .type = "p",
                  .type_instance = "ti",
                  .meta =
                      (notification_meta_t[]){
                          {
                              .name = "string",
                              .type = NM_TYPE_STRING,
                              .nm_value.nm_string = "\t\\",
                          },
                          {
                              .name = "signed:int",
                              .type = NM_TYPE_SIGNED_INT,
                              .nm_value.nm_signed_int = INT64_MIN,
                          },
                          {
                              .name = "unsigned",
                              .type = NM_TYPE_UNSIGNED_INT,
                              .nm_value.nm_unsigned_int = UINT64_MAX,
                          },
                          {
                              .name = "double",
                              .type = NM_TYPE_DOUBLE,
                              .nm_value.nm_double = 0.1,
                          },
                          {
                              .name = "true",
                              .type = NM_TYPE_BOOLEAN,
                              .nm_value.nm_boolean = true,
                          },
                          {
                              .name = "false",
                              .type = NM_TYPE_BOOLEAN,
                              .nm_value.nm_boolean = false,
                          },
                          {
                              .name = "null string",
                              .type = NM_TYPE_STRING,
                          },
                          {
                              .name = "invalid type",
                              .type = 42,
                          },
                      },
              },
          .want =
              "[{\"labels\":{\"alertname\":\"collectd_p\",\"instance\":\"h\","
              "\"p\":\"ti\",\"service\":\"collectd\"},"
              "\"annotations\":{\"severity\":\"OKAY\",\"summary\":\"m\","
              "\"string\":\"\\t\\\\\","
              "\"signed_int\":\"-9223372036854775808\",\"unsigned\":"
              "\"18446744073709551615\",\"double\":\"0.1\",\"true\":\"true\","
              "\"false\":\"false\",\"null string\":null,\"invalid type\":null},"
              "\"startsAt\":\"2015-11-23T13:16:46.125000000Z\",\"endsAt\":"
              "\"2015-11-23T13:16:46.125000000Z\"}]",
      },
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].title);

    notification_t *n = &cases[i].n;
    for (notification_meta_t *m = n->meta; m != NULL; m = m->next)
      m->next = (m->type == 42) ? NULL : m + 1;

    char got[1024];
    CHECK_ZERO(format_json_notification(got, sizeof(got), n));
    EXPECT_EQ_STR(cases[i].want, got);

    /* The output is truncated if the buffer is too small. */
    char small[32];
    CHECK_ZERO(format_json_notification(small, sizeof(small), n));
    got[sizeof(small) - 1] = '\0';
    EXPECT_EQ_STR(got, small);
  }

  return 0;
}

int main(void) {
  RUN_TEST(notification);

  END_TEST;
}
