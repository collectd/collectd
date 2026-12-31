/**
 * collectd - src/utils_format_stackdriver_test.c
 * ISC license
 *
 * Copyright (C) 2017  Florian Forster
 *
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 *
 * Authors:
 *   Florian Forster <octo at collectd.org>
 **/

#include "collectd.h"

#include "testing.h"

#include "utils_cache.h"

/* Keep the start time and start value of cumulative metrics. */
static int test_get_int(value_list_t const *vl, char const *key,
                        int64_t *value);
static int test_get_uint(value_list_t const *vl, char const *key,
                         uint64_t *value);
static int test_add_int(value_list_t const *vl, char const *key, int64_t value);
static int test_add_uint(value_list_t const *vl, char const *key,
                         uint64_t value);

#define uc_meta_data_get_signed_int test_get_int
#define uc_meta_data_get_unsigned_int test_get_uint
#define uc_meta_data_add_signed_int test_add_int
#define uc_meta_data_add_unsigned_int test_add_uint

#include "utils/format_stackdriver/format_stackdriver.c" /* sic */

static bool test_state_set;
static int64_t test_start_value[2];
static uint64_t test_start_time;

/* The key is "stackdriver:start_value[%d]". */
static int test_index(char const *key) {
  return (strstr(key, "[1]") != NULL) ? 1 : 0;
}

static int test_get_int(__attribute__((unused)) value_list_t const *vl,
                        char const *key, int64_t *value) {
  *value = test_start_value[test_index(key)];
  return test_state_set ? 0 : -ENOENT;
}

static int test_get_uint(__attribute__((unused)) value_list_t const *vl,
                         __attribute__((unused)) char const *key,
                         uint64_t *value) {
  *value = test_start_time;
  return test_state_set ? 0 : -ENOENT;
}

static int test_add_int(__attribute__((unused)) value_list_t const *vl,
                        char const *key, int64_t value) {
  test_start_value[test_index(key)] = value;
  return 0;
}

static int test_add_uint(__attribute__((unused)) value_list_t const *vl,
                         __attribute__((unused)) char const *key,
                         uint64_t value) {
  test_start_time = value;
  return 0;
}

DEF_TEST(sd_format_metric_descriptor) {
  value_list_t vl = {
      .host = "example.com",
      .plugin = "unit-test",
      .type = "example",
  };
  char got[1024];

  data_set_t ds_single = {
      .type = "example",
      .ds_num = 1,
      .ds =
          &(data_source_t){
              .name = "value",
              .type = DS_TYPE_GAUGE,
              .min = NAN,
              .max = NAN,
          },
  };
  EXPECT_EQ_INT(
      0, sd_format_metric_descriptor(got, sizeof(got), &ds_single, &vl, 0));
  char const *want_single =
      "{\"type\":\"custom.googleapis.com/collectd/unit_test/"
      "example\",\"metricKind\":\"GAUGE\",\"valueType\":\"DOUBLE\",\"labels\":["
      "{\"key\":\"host\",\"valueType\":\"STRING\"},{\"key\":\"plugin_"
      "instance\",\"valueType\":\"STRING\"},{\"key\":\"type_instance\","
      "\"valueType\":\"STRING\"}]}";
  EXPECT_EQ_STR(want_single, got);

  data_set_t ds_double = {
      .type = "example",
      .ds_num = 2,
      .ds =
          (data_source_t[]){
              {.name = "one", .type = DS_TYPE_DERIVE, .min = 0, .max = NAN},
              {.name = "two", .type = DS_TYPE_DERIVE, .min = 0, .max = NAN},
          },
  };
  EXPECT_EQ_INT(
      0, sd_format_metric_descriptor(got, sizeof(got), &ds_double, &vl, 0));
  char const *want_double =
      "{\"type\":\"custom.googleapis.com/collectd/unit_test/"
      "example_one\",\"metricKind\":\"CUMULATIVE\",\"valueType\":\"INT64\","
      "\"labels\":[{\"key\":\"host\",\"valueType\":\"STRING\"},{\"key\":"
      "\"plugin_instance\",\"valueType\":\"STRING\"},{\"key\":\"type_"
      "instance\",\"valueType\":\"STRING\"}]}";
  EXPECT_EQ_STR(want_double, got);
  return 0;
}

/* What precedes and follows the metric kind of a time series. */
#define SERIES(type, labels)                                                   \
  "{\"metric\":{\"type\":\"custom.googleapis.com/collectd/" type "\","         \
  "\"labels\":{" labels "}},\"resource\":{\"type\":\"gce_instance\","          \
  "\"labels\":{\"project_id\":\"test\",\"zone\":\"a \\\\ b\"}},"
#define LABELS                                                                 \
  "\"host\":\"example.com\",\"plugin_instance\":\"\\\"quoted\\\"\","           \
  "\"type_instance\":\"\xc3\xa4\\n\""

DEF_TEST(sd_output_format) {
  struct {
    char const *title;
    int ds_type[2];
    size_t ds_num;
    value_t first[2];
    value_t values[2];
    char const *want;
  } cases[] = {
      {
          .title = "gauge",
          .ds_type = {DS_TYPE_GAUGE},
          .ds_num = 1,
          .values = {{.gauge = -0.1}},
          .want = SERIES(
              "unit_test/a_b",
              LABELS) "\"metricKind\":\"GAUGE\",\"valueType\":\"DOUBLE\","
                      "\"points\":[{\"interval\":{\"endTime\":"
                      "\"2020-06-24T08:28:50Z\"},\"value\":{\"doubleValue\":"
                      "-0.10000000000000000555}}]}",
      },
      {
          .title = "integral gauge",
          .ds_type = {DS_TYPE_GAUGE},
          .ds_num = 1,
          .values = {{.gauge = 42}},
          .want = SERIES(
              "unit_test/a_b",
              LABELS) "\"metricKind\":\"GAUGE\",\"valueType\":\"DOUBLE\","
                      "\"points\":[{\"interval\":{\"endTime\":"
                      "\"2020-06-24T08:28:50Z\"},\"value\":{\"doubleValue\":42."
                      "0}}]}",
      },
      {
          .title = "NaN",
          .ds_type = {DS_TYPE_GAUGE},
          .ds_num = 1,
          .values = {{.gauge = NAN}},
          .want = "",
      },
      {
          .title = "absolute",
          .ds_type = {DS_TYPE_ABSOLUTE},
          .ds_num = 1,
          .values = {{.absolute = UINT64_MAX}},
          .want = SERIES(
              "unit_test/a_b",
              LABELS) "\"metricKind\":\"GAUGE\",\"valueType\":\"INT64\","
                      "\"points\":[{\"interval\":{\"endTime\":"
                      "\"2020-06-24T08:28:50Z\"},\"value\":{\"int64Value\":"
                      "\"18446744073709551615\"}}]}",
      },
      {
          .title = "derive and counter",
          .ds_type = {DS_TYPE_DERIVE, DS_TYPE_COUNTER},
          .ds_num = 2,
          .first = {{.derive = -5}, {.counter = 1}},
          .values = {{.derive = 10}, {.counter = 43}},
          .want = SERIES(
              "unit_test/a_b",
              LABELS) "\"metricKind\":\"CUMULATIVE\",\"valueType\":\"INT64\","
                      "\"points\":[{\"interval\":{\"endTime\":"
                      "\"2020-06-24T08:28:50Z\",\"startTime\":"
                      "\"2020-06-24T08:28:40Z\"},\"value\":{\"int64Value\":"
                      "\"15\"}}]}," SERIES(
                          "unit_test/a_b_two",
                          LABELS) "\"metricKind\":\"CUMULATIVE\",\"valueType\":"
                                  "\"INT64\","
                                  "\"points\":[{\"interval\":{\"endTime\":"
                                  "\"2020-06-24T08:28:50Z\",\"startTime\":"
                                  "\"2020-06-24T08:28:40Z\"},\"value\":{"
                                  "\"int64Value\":"
                                  "\"42\"}}]}",
      },
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].title);

    data_set_t ds = {
        .type = "a.b",
        .ds_num = cases[i].ds_num,
        .ds =
            (data_source_t[]){
                {.name = "value", .type = cases[i].ds_type[0]},
                {.name = "two", .type = cases[i].ds_type[1]},
            },
    };
    value_list_t vl = {
        .values = cases[i].first,
        .values_len = cases[i].ds_num,
        .time = TIME_T_TO_CDTIME_T(1592987320),
        .interval = TIME_T_TO_CDTIME_T(10),
        .host = "example.com",
        .plugin = "unit-test",
        .plugin_instance = "\"quoted\"",
        .type = "a.b",
        .type_instance = "\xc3\xa4\n",
    };

    sd_resource_t *res = sd_resource_create("gce_instance");
    CHECK_NOT_NULL(res);
    CHECK_ZERO(sd_resource_add_label(res, "project_id", "test"));
    CHECK_ZERO(sd_resource_add_label(res, "zone", "a \\ b"));
    sd_output_t *out = sd_output_create(res);
    CHECK_NOT_NULL(out);

    EXPECT_EQ_INT(ENOENT, sd_output_add(out, &ds, &vl));
    CHECK_ZERO(sd_output_register_metric(out, &ds, &vl));

    /* The first values of cumulative metrics are not sent. */
    test_state_set = false;
    if (cases[i].ds_type[0] == DS_TYPE_DERIVE) {
      CHECK_ZERO(sd_output_add(out, &ds, &vl));
      char *got = sd_output_reset(out);
      EXPECT_EQ_STR("{\"timeSeries\":[]}", got);
      sfree(got);
    }
    test_state_set = true;
    vl.values = cases[i].values;
    vl.time = TIME_T_TO_CDTIME_T(1592987330);

    char want[2048];
    ssnprintf(want, sizeof(want), "{\"timeSeries\":[%s]}", cases[i].want);

    /* The output can be used again after a reset. */
    for (int j = 0; j < 2; j++) {
      CHECK_ZERO(sd_output_add(out, &ds, &vl));
      if (cases[i].want[0] != 0)
        EXPECT_EQ_INT(EEXIST, sd_output_add(out, &ds, &vl));

      char *got = sd_output_reset(out);
      EXPECT_EQ_STR(want, got);
      sfree(got);
    }

    sd_output_destroy(out);
  }

  return 0;
}

DEF_TEST(sd_output_full) {
  sd_output_t *out = sd_output_create(sd_resource_create("global"));
  CHECK_NOT_NULL(out);

  data_set_t ds = {
      .type = "full",
      .ds_num = 1,
      .ds = &(data_source_t){.name = "value", .type = DS_TYPE_GAUGE},
  };

  /* Metrics are added until the request exceeds 64 KiB. */
  int status = 0;
  int num = 0;
  while ((status == 0) && (num < 1000)) {
    value_list_t vl = {
        .values = &(value_t){.gauge = 1},
        .values_len = 1,
        .time = TIME_T_TO_CDTIME_T(1592987320),
        .host = "h",
        .plugin = "p",
        .type = "full",
    };
    ssnprintf(vl.type_instance, sizeof(vl.type_instance), "%04d", num);
    CHECK_ZERO((num == 0) ? sd_output_register_metric(out, &ds, &vl) : 0);
    status = sd_output_add(out, &ds, &vl);
    num++;
  }
  EXPECT_EQ_INT(ENOBUFS, status);

  /* The metric that exceeded the limit is part of the request. */
  char *got = sd_output_reset(out);
  CHECK_NOT_NULL(got);
  size_t const one = strlen(
      "{\"metric\":{\"type\":\"custom.googleapis.com/collectd/p/full\","
      "\"labels\":{\"host\":\"h\",\"plugin_instance\":\"\",\"type_instance\":"
      "\"0000\"}},\"resource\":{\"type\":\"global\"},\"metricKind\":\"GAUGE\","
      "\"valueType\":\"DOUBLE\",\"points\":[{\"interval\":{\"endTime\":"
      "\"2020-06-24T08:28:40Z\"},\"value\":{\"doubleValue\":1.0}}]},");
  size_t const frame = strlen("{\"timeSeries\":[") - strlen(",");
  EXPECT_EQ_INT((65535 - frame) / one + 1, num);
  EXPECT_EQ_INT(frame + num * one + strlen("]}"), strlen(got));

  sfree(got);
  sd_output_destroy(out);
  return 0;
}

int main(int argc, char **argv) {
  RUN_TEST(sd_format_metric_descriptor);
  RUN_TEST(sd_output_format);
  RUN_TEST(sd_output_full);

  END_TEST;
}
