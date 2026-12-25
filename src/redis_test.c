/**
 * collectd - src/redis_test.c
 *
 * Copyright(c) 2026 Florian octo Forster. All rights reserved.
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
 *
 * Authors:
 *   Florian octo Forster <octo at collectd.org>
 **/

#include "redis.c"
#include "testing.h"

DEF_TEST(get_info_value) {
  /* A value longer than MAX_REDIS_VAL_SIZE must be rejected, not truncated. */
  char too_long_info[MAX_REDIS_VAL_SIZE + 64];
  char *w = too_long_info;
  w += ssnprintf(w, sizeof(too_long_info), "keyspace_hits:");
  for (size_t i = 0; i < MAX_REDIS_VAL_SIZE + 16; i++)
    *w++ = '1';
  *w++ = '\r';
  *w++ = '\n';
  *w = '\0';

  struct {
    char const *info;
    char const *field_name;
    int ds_type;
    int want_status;
    value_t want_value;
  } cases[] = {
      {
          .info = "# CPU\r\n"
                  "used_cpu_sys:0.015000\r\n"
                  "used_cpu_user:0.030000\r\n"
                  "used_cpu_sys_children:0.000000\r\n"
                  "used_cpu_user_children:0.000000\r\n",
          .field_name = "used_cpu_user",
          .ds_type = DS_TYPE_GAUGE,
          .want_status = 0,
          .want_value = {.gauge = 0.03},
      },
      {
          .info =
              "# Keyspace\r\nkeyspace_hits:1234\r\nkeyspace_misses:5678\r\n",
          .field_name = "keyspace_misses",
          .ds_type = DS_TYPE_DERIVE,
          .want_status = 0,
          .want_value = {.derive = 5678},
      },
      /* The field is not present in the reply. */
      {
          .info = "# Server\r\nredis_version:7.0.15\r\n",
          .field_name = "keyspace_hits",
          .ds_type = DS_TYPE_DERIVE,
          .want_status = -1,
          .want_value = {.derive = 0},
      },
      /* The field is present, but it has no value. */
      {
          .info = "uptime_in_seconds:\r\n",
          .field_name = "uptime_in_seconds",
          .ds_type = DS_TYPE_GAUGE,
          .want_status = -1,
          .want_value = {.gauge = 0},
      },
      /* The field's value is not a number. */
      {
          .info = "used_memory_human:not-a-number\r\n",
          .field_name = "used_memory_human",
          .ds_type = DS_TYPE_GAUGE,
          .want_status = -1,
          .want_value = {.gauge = 0},
      },
      /* The value is too long to fit into the internal buffer. */
      {
          .info = too_long_info,
          .field_name = "keyspace_hits",
          .ds_type = DS_TYPE_DERIVE,
          .want_status = -1,
          .want_value = {.derive = 0},
      },
      /* The field name is looked up with strstr(3), so it is also found within
       * a longer field name. The character following the match is '_' rather
       * than ':', so the value cannot be parsed and the call fails. */
      {
          .info = "used_cpu_user_children:2.500000\r\n",
          .field_name = "used_cpu_user",
          .ds_type = DS_TYPE_GAUGE,
          .want_status = -1,
          .want_value = {.gauge = 0},
      },
  };

  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    printf("# Case %" PRIsz ": field `%s'\n", i, cases[i].field_name);

    value_t val = {0};
    EXPECT_EQ_INT(cases[i].want_status,
                  redis_get_info_value(cases[i].info, cases[i].field_name,
                                       cases[i].ds_type, &val));

    if (cases[i].want_status != 0)
      continue;

    if (cases[i].ds_type == DS_TYPE_GAUGE)
      EXPECT_EQ_DOUBLE(cases[i].want_value.gauge, val.gauge);
    else
      EXPECT_EQ_UINT64((uint64_t)cases[i].want_value.derive,
                       (uint64_t)val.derive);
  }

  return 0;
}

int main(void) {
  RUN_TEST(get_info_value);
  END_TEST;
}
