/**
 * collectd - src/utils/format_kairosdb/format_kairosdb_test.c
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

#include "testing.h"
#include "utils/common/common.h"
#include "utils/format_kairosdb/format_kairosdb.h"
#include "utils_cache.h"

DEF_TEST(metric_family) {
  struct {
    char const *title;
    metric_type_t type;
    value_t value;
    format_kairosdb_opts_t *opts;
    char const *want;
    bool want_err;
  } cases[] = {
      {
          .title = "gauge",
          .type = METRIC_TYPE_GAUGE,
          .value.gauge = 97.1,
          .want = "[{\"name\":\"unit.test\",\"timestamp\":1592987324125,"
                  "\"value\":97.099999999999994316}]",
      },
      {
          .title = "integral gauge",
          .type = METRIC_TYPE_GAUGE,
          .value.gauge = -42,
          .want = "[{\"name\":\"unit.test\",\"timestamp\":1592987324125,"
                  "\"value\":-42.0}]",
      },
      {
          .title = "gauge that is not a number",
          .type = METRIC_TYPE_GAUGE,
          .value.gauge = NAN,
          .want = "[{\"name\":\"unit.test\",\"timestamp\":1592987324125,"
                  "\"value\":null}]",
      },
      {
          .title = "infinite gauge",
          .type = METRIC_TYPE_GAUGE,
          .value.gauge = INFINITY,
          .want = "[{\"name\":\"unit.test\",\"timestamp\":1592987324125,"
                  "\"value\":null}]",
      },
      {
          .title = "counter",
          .type = METRIC_TYPE_COUNTER,
          .value.counter = INT64_MAX,
          .want = "[{\"name\":\"unit.test\",\"timestamp\":1592987324125,"
                  "\"value\":9223372036854775807}]",
      },
      {
          .title = "floating point counter",
          .type = METRIC_TYPE_COUNTER_FP,
          .value.counter_fp = 1e300,
          .want = "[{\"name\":\"unit.test\",\"timestamp\":1592987324125,"
                  "\"value\":1.0000000000000000525e+300}]",
      },
      {
          .title = "infinite floating point counter",
          .type = METRIC_TYPE_COUNTER_FP,
          .value.counter_fp = INFINITY,
          .want_err = true,
      },
      {
          .title = "up-down counter",
          .type = METRIC_TYPE_UP_DOWN,
          .value.up_down = INT64_MIN,
          .want = "[{\"name\":\"unit.test\",\"timestamp\":1592987324125,"
                  "\"value\":-9223372036854775808}]",
      },
      {
          .title = "floating point up-down counter",
          .type = METRIC_TYPE_UP_DOWN_FP,
          .value.up_down_fp = -0.5,
          .want = "[{\"name\":\"unit.test\",\"timestamp\":1592987324125,"
                  "\"value\":-0.5}]",
      },
      {
          .title = "floating point up-down counter that is not a number",
          .type = METRIC_TYPE_UP_DOWN_FP,
          .value.up_down_fp = NAN,
          .want_err = true,
      },
      {
          .title = "untyped",
          .type = METRIC_TYPE_UNTYPED,
          .want_err = true,
      },
      {
          .title = "prefix and time to live",
          .type = METRIC_TYPE_COUNTER,
          .value.counter = 1,
          .opts =
              &(format_kairosdb_opts_t){
                  .ttl_secs = 300,
                  .metrics_prefix = "collectd.",
              },
          .want = "[{\"name\":\"collectd.unit.test\",\"timestamp\":"
                  "1592987324125,\"value\":1,\"ttl\":300}]",
      },
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].title);

    metric_family_t fam = {
        .name = "unit.test",
        .type = cases[i].type,
    };
    CHECK_ZERO(metric_family_metric_append(
        &fam, (metric_t){
                  .value = cases[i].value,
                  .time = MS_TO_CDTIME_T(1592987324125),
              }));

    strbuf_t buf = STRBUF_CREATE;
    int status = format_kairosdb_metric_family(&buf, &fam, cases[i].opts);
    EXPECT_EQ_INT(cases[i].want_err, status != 0);
    if (cases[i].want_err)
      EXPECT_EQ_INT(0, buf.pos);
    else
      EXPECT_EQ_STR(cases[i].want, buf.ptr);

    STRBUF_DESTROY(buf);
    metric_family_metric_reset(&fam);
  }

  return 0;
}

DEF_TEST(tags) {
  metric_family_t fam = {
      .name = "unit.test",
      .type = METRIC_TYPE_COUNTER,
  };
  CHECK_ZERO(metric_family_append(&fam, "name", "quote \" and \\",
                                  (value_t){.counter = 1}, NULL));
  CHECK_ZERO(metric_family_append(&fam, "path", "/var/\xc3\xa4\n",
                                  (value_t){.counter = 2}, NULL));

  strbuf_t buf = STRBUF_CREATE;
  CHECK_ZERO(format_kairosdb_metric_family(&buf, &fam, NULL));
  EXPECT_EQ_STR("[{\"name\":\"unit.test\",\"timestamp\":0,\"value\":1,"
                "\"tags\":{\"name\":\"quote \\\" and \\\\\"}},"
                "{\"name\":\"unit.test\",\"timestamp\":0,\"value\":2,"
                "\"tags\":{\"path\":\"/var/\xc3\xa4\\n\"}}]",
                buf.ptr);

  STRBUF_DESTROY(buf);
  metric_family_metric_reset(&fam);
  return 0;
}

DEF_TEST(store_rates) {
  format_kairosdb_opts_t opts = {.store_rates = true};
  metric_family_t fam = {
      .name = "unit.test.rate",
      .type = METRIC_TYPE_COUNTER,
  };
  CHECK_ZERO(metric_family_metric_append(
      &fam, (metric_t){
                .value.counter = 100,
                .time = TIME_T_TO_CDTIME_T(1592987320),
                .interval = TIME_T_TO_CDTIME_T(10),
            }));

  /* The rate is unknown until there are two values. */
  CHECK_ZERO(uc_update(&fam));
  strbuf_t buf = STRBUF_CREATE;
  CHECK_ZERO(format_kairosdb_metric_family(&buf, &fam, &opts));
  EXPECT_EQ_STR("[{\"name\":\"unit.test.rate\",\"timestamp\":1592987320000,"
                "\"value\":null}]",
                buf.ptr);
  strbuf_reset(&buf);

  fam.metric.ptr[0].value.counter = 125;
  fam.metric.ptr[0].time = TIME_T_TO_CDTIME_T(1592987330);
  CHECK_ZERO(uc_update(&fam));
  CHECK_ZERO(format_kairosdb_metric_family(&buf, &fam, &opts));
  EXPECT_EQ_STR("[{\"name\":\"unit.test.rate\",\"timestamp\":1592987330000,"
                "\"value\":2.5}]",
                buf.ptr);

  STRBUF_DESTROY(buf);
  metric_family_metric_reset(&fam);
  return 0;
}

DEF_TEST(append) {
  metric_family_t fam = {
      .name = "a",
      .type = METRIC_TYPE_COUNTER,
  };
  CHECK_ZERO(
      metric_family_append(&fam, NULL, NULL, (value_t){.counter = 1}, NULL));

  char const *want_one = "[{\"name\":\"a\",\"timestamp\":0,\"value\":1}]";
  char const *want_two = "[{\"name\":\"a\",\"timestamp\":0,\"value\":1},"
                         "{\"name\":\"a\",\"timestamp\":0,\"value\":1}]";

  /* The buffer has space for two metrics, but not for three. */
  char mem[100];
  strbuf_t buf = STRBUF_CREATE_FIXED(mem, sizeof(mem));
  CHECK_ZERO(format_kairosdb_metric_family(&buf, &fam, NULL));
  EXPECT_EQ_STR(want_one, buf.ptr);
  CHECK_ZERO(format_kairosdb_metric_family(&buf, &fam, NULL));
  EXPECT_EQ_STR(want_two, buf.ptr);

  EXPECT_EQ_INT(ENOBUFS, format_kairosdb_metric_family(&buf, &fam, NULL));
  EXPECT_EQ_STR(want_two, buf.ptr);
  EXPECT_EQ_INT(strlen(want_two), buf.pos);

  STRBUF_DESTROY(buf);
  metric_family_metric_reset(&fam);
  return 0;
}

int main(void) {
  RUN_TEST(metric_family);
  RUN_TEST(tags);
  RUN_TEST(store_rates);
  RUN_TEST(append);

  END_TEST;
}
