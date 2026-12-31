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
#include "utils/common/common.h"
#include "utils/format_stackdriver/format_stackdriver.h"
#include "utils_cache.h"

DEF_TEST(sd_format_metric_descriptor) {
  struct {
    char *name;
    metric_type_t type;
    label_pair_t *labels;
    size_t labels_num;
    char *want;
    int want_err;
  } cases[] = {
      {
          .name = "gauge_metric",
          .type = METRIC_TYPE_GAUGE,
          .want = "{\"type\":\"custom.googleapis.com/collectd/"
                  "gauge_metric\",\"metricKind\":\"GAUGE\",\"valueType\":"
                  "\"DOUBLE\",\"labels\":[]}",
      },
      {
          .name = "counter_metric",
          .type = METRIC_TYPE_COUNTER,
          .want = "{\"type\":\"custom.googleapis.com/collectd/"
                  "counter_metric\",\"metricKind\":\"CUMULATIVE\","
                  "\"valueType\":\"INT64\",\"labels\":[]}",
      },
      {
          .name = "fpcounter_metric",
          .type = METRIC_TYPE_COUNTER_FP,
          .want = "{\"type\":\"custom.googleapis.com/collectd/"
                  "fpcounter_metric\",\"metricKind\":\"CUMULATIVE\","
                  "\"valueType\":\"DOUBLE\",\"labels\":[]}",
      },
      {
          .name = "untyped_metric",
          .type = METRIC_TYPE_UNTYPED,
          .want_err = 1,
      },
      {
          .name = "metric_with_labels",
          .type = METRIC_TYPE_GAUGE,
          .labels =
              (label_pair_t[]){
                  {"region", "here be dragons"},
                  {"instance", "example.com"},
              },
          .labels_num = 2,
          .want = "{\"type\":\"custom.googleapis.com/collectd/"
                  "metric_with_labels\",\"metricKind\":\"GAUGE\",\"valueType\":"
                  "\"DOUBLE\",\"labels\":[{\"key\":\"instance\",\"valueType\":"
                  "\"STRING\"},{\"key\":\"region\",\"valueType\":\"STRING\"}]}",
      },
      {
          .name = "stored:aggregation:metric",
          .type = METRIC_TYPE_GAUGE,
          .want = "{\"type\":\"custom.googleapis.com/collectd/"
                  "stored_aggregation_metric\",\"metricKind\":\"GAUGE\","
                  "\"valueType\":\"DOUBLE\",\"labels\":[]}",
      },
  };

  for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
    printf("## Case %zu: %s\n", i, cases[i].name);
    metric_family_t fam = {
        .name = cases[i].name,
        .type = cases[i].type,
    };
    metric_t m = {
        .family = &fam,
    };
    for (size_t j = 0; j < cases[i].labels_num; j++) {
      label_pair_t *l = cases[i].labels + j;
      EXPECT_EQ_INT(0, metric_label_set(&m, l->name, l->value));
    }

    strbuf_t buf = STRBUF_CREATE;
    EXPECT_EQ_INT(cases[i].want_err, sd_format_metric_descriptor(&buf, &m));
    if (cases[i].want_err) {
      continue;
    }

    EXPECT_EQ_STR(cases[i].want, buf.ptr);

    STRBUF_DESTROY(buf);
    metric_reset(&m);
  }

  return 0;
}

DEF_TEST(sd_output_add_counter) {
  struct {
    char *name;
    metric_type_t type;
    metric_t samples[4];
    size_t samples_num;
    size_t add; // index of the sample passed to sd_output_add()
    bool want_series;
  } cases[] = {
      {
          .name = "increasing",
          .type = METRIC_TYPE_COUNTER,
          .samples = {{.value.counter = 1000, .time = TIME_T_TO_CDTIME_T(100)},
                      {.value.counter = 1100, .time = TIME_T_TO_CDTIME_T(110)}},
          .samples_num = 2,
          .add = 1,
          .want_series = true,
      },
      {
          .name = "older_than_first_sample",
          .type = METRIC_TYPE_COUNTER,
          .samples = {{.value.counter = 1000, .time = TIME_T_TO_CDTIME_T(100)},
                      {.value.counter = 990, .time = TIME_T_TO_CDTIME_T(90)}},
          .samples_num = 2,
          .add = 1,
      },
      {
          .name = "reset_with_same_timestamp",
          .type = METRIC_TYPE_COUNTER,
          .samples = {{.value.counter = 1000, .time = TIME_T_TO_CDTIME_T(100)},
                      {.value.counter = 1100, .time = TIME_T_TO_CDTIME_T(110)},
                      {.value.counter = 10, .time = TIME_T_TO_CDTIME_T(110)}},
          .samples_num = 3,
          .add = 2,
      },
      {
          .name = "reset_while_queued",
          .type = METRIC_TYPE_COUNTER,
          .samples = {{.value.counter = 1, .time = TIME_T_TO_CDTIME_T(100)},
                      {.value.counter = 10, .time = TIME_T_TO_CDTIME_T(110)},
                      {.value.counter = 100, .time = TIME_T_TO_CDTIME_T(120)},
                      {.value.counter = 50, .time = TIME_T_TO_CDTIME_T(130)}},
          .samples_num = 4,
          .add = 1,
      },
      {
          .name = "fp_older_than_first_sample",
          .type = METRIC_TYPE_COUNTER_FP,
          .samples = {{.value.counter_fp = 10.5,
                       .time = TIME_T_TO_CDTIME_T(100)},
                      {.value.counter_fp = 9.5,
                       .time = TIME_T_TO_CDTIME_T(90)}},
          .samples_num = 2,
          .add = 1,
      },
      {
          .name = "fp_not_finite",
          .type = METRIC_TYPE_COUNTER_FP,
          .samples = {{.value.counter_fp = 10.5,
                       .time = TIME_T_TO_CDTIME_T(100)},
                      {.value.counter_fp = INFINITY,
                       .time = TIME_T_TO_CDTIME_T(110)}},
          .samples_num = 2,
          .add = 1,
      },
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].name);
    metric_family_t fam = {
        .name = cases[i].name,
        .type = cases[i].type,
    };
    for (size_t j = 0; j < cases[i].samples_num; j++) {
      metric_t *m = cases[i].samples + j;
      m->family = &fam;
      m->interval = TIME_T_TO_CDTIME_T(10);
      // Fails for samples that are too old; they are written regardless.
      uc_update(&(metric_family_t){
          .name = fam.name,
          .type = fam.type,
          .metric = {.ptr = m, .num = 1},
      });
      m->family = &fam;
    }

    sd_output_t *out = sd_output_create(sd_resource_create("global"));
    CHECK_NOT_NULL(out);
    metric_t const *m = cases[i].samples + cases[i].add;
    EXPECT_EQ_INT(0, sd_output_register_metric(out, m));
    EXPECT_EQ_INT(0, sd_output_add(out, m));

    char *got = sd_output_reset(out);
    CHECK_NOT_NULL(got);
    bool got_series = strstr(got, "startTime") != NULL;
    EXPECT_EQ_INT(cases[i].want_series, got_series);
    if (!cases[i].want_series) {
      EXPECT_EQ_STR("{\"timeSeries\":[]}", got);
    }

    sfree(got);
    sd_output_destroy(out);
  }

  return 0;
}

DEF_TEST(sd_output_format) {
  struct {
    char *name;
    metric_type_t type;
    value_t first;
    value_t value;
    label_pair_t *labels;
    size_t labels_num;
    char const *want; // everything after the resource
  } cases[] = {
      {
          .name = "format.gauge",
          .type = METRIC_TYPE_GAUGE,
          .value.gauge = 42,
          .want = "\"metricKind\":\"GAUGE\",\"valueType\":\"DOUBLE\","
                  "\"points\":[{\"interval\":{\"endTime\":"
                  "\"2020-06-24T08:28:50Z\"},\"value\":{\"doubleValue\":42.0}}"
                  "]",
      },
      {
          .name = "format.counter",
          .type = METRIC_TYPE_COUNTER,
          .first.counter = 1,
          .value.counter = UINT64_MAX,
          .want = "\"metricKind\":\"CUMULATIVE\",\"valueType\":\"INT64\","
                  "\"points\":[{\"interval\":{\"endTime\":"
                  "\"2020-06-24T08:28:50Z\",\"startTime\":"
                  "\"2020-06-24T08:28:40Z\"},\"value\":{\"int64Value\":"
                  "\"18446744073709551614\"}}]",
      },
      {
          .name = "format.counter_fp",
          .type = METRIC_TYPE_COUNTER_FP,
          .first.counter_fp = 0.25,
          .value.counter_fp = 1.5,
          .want = "\"metricKind\":\"CUMULATIVE\",\"valueType\":\"DOUBLE\","
                  "\"points\":[{\"interval\":{\"endTime\":"
                  "\"2020-06-24T08:28:50Z\",\"startTime\":"
                  "\"2020-06-24T08:28:40Z\"},\"value\":{\"doubleValue\":1.25}}"
                  "]",
      },
      {
          .name = "format.up_down",
          .type = METRIC_TYPE_UP_DOWN,
          .value.up_down = -42,
          .want = "\"metricKind\":\"GAUGE\",\"valueType\":\"INT64\","
                  "\"points\":[{\"interval\":{\"endTime\":"
                  "\"2020-06-24T08:28:50Z\"},\"value\":{\"int64Value\":\"-42\"}"
                  "}]",
      },
      {
          .name = "format.up_down_fp",
          .type = METRIC_TYPE_UP_DOWN_FP,
          .value.up_down_fp = -0.1,
          .labels =
              (label_pair_t[]){
                  {"a", "\"quoted\""},
                  {"b", "\xc3\xa4\n"},
              },
          .labels_num = 2,
          .want = "\"metricKind\":\"GAUGE\",\"valueType\":\"DOUBLE\","
                  "\"points\":[{\"interval\":{\"endTime\":"
                  "\"2020-06-24T08:28:50Z\"},\"value\":{\"doubleValue\":"
                  "-0.10000000000000000555}}]",
      },
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].name);

    metric_family_t fam = {
        .name = cases[i].name,
        .type = cases[i].type,
    };
    CHECK_ZERO(metric_family_metric_append(
        &fam, (metric_t){
                  .value = cases[i].first,
                  .time = TIME_T_TO_CDTIME_T(1592987320),
                  .interval = TIME_T_TO_CDTIME_T(10),
              }));
    metric_t *m = fam.metric.ptr;
    for (size_t j = 0; j < cases[i].labels_num; j++) {
      CHECK_ZERO(metric_label_set(m, cases[i].labels[j].name,
                                  cases[i].labels[j].value));
    }
    CHECK_ZERO(uc_update(&fam));
    m->value = cases[i].value;
    m->time = TIME_T_TO_CDTIME_T(1592987330);
    CHECK_ZERO(uc_update(&fam));

    sd_resource_t *res = sd_resource_create("gce_instance");
    CHECK_NOT_NULL(res);
    CHECK_ZERO(sd_resource_add_label(res, "project_id", "test"));
    CHECK_ZERO(sd_resource_add_label(res, "zone", "a \\ b"));
    sd_output_t *out = sd_output_create(res);
    CHECK_NOT_NULL(out);

    EXPECT_EQ_INT(ENOENT, sd_output_add(out, m));
    CHECK_ZERO(sd_output_register_metric(out, m));

    char name[64];
    sstrncpy(name, cases[i].name, sizeof(name));
    *strchr(name, '.') = '_';
    char want[1024];
    ssnprintf(want, sizeof(want),
              "{\"timeSeries\":[{\"metric\":{\"type\":"
              "\"custom.googleapis.com/collectd/%s\"%s},\"resource\":{\"type\":"
              "\"gce_instance\",\"labels\":{\"project_id\":\"test\",\"zone\":"
              "\"a \\\\ b\"}},%s}]}",
              name,
              (cases[i].labels_num == 0)
                  ? ""
                  : ",\"labels\":{\"a\":\"\\\"quoted\\\"\",\"b\":"
                    "\"\xc3\xa4\\n\"}",
              cases[i].want);

    /* The output can be used again after a reset. */
    for (int j = 0; j < 2; j++) {
      CHECK_ZERO(sd_output_add(out, m));
      EXPECT_EQ_INT(EEXIST, sd_output_add(out, m));

      char *got = sd_output_reset(out);
      EXPECT_EQ_STR(want, got);
      sfree(got);
    }

    sd_output_destroy(out);
    metric_family_metric_reset(&fam);
  }

  return 0;
}

DEF_TEST(sd_output_full) {
  sd_output_t *out = sd_output_create(sd_resource_create("global"));
  CHECK_NOT_NULL(out);

  /* Metrics are added until the request exceeds 64 KiB. */
  metric_family_t fam = {
      .name = "full",
      .type = METRIC_TYPE_GAUGE,
  };
  int status = 0;
  int num = 0;
  while ((status == 0) && (num < 1000)) {
    char value[16];
    ssnprintf(value, sizeof(value), "%04d", num);
    metric_family_append(&fam, "num", value, (value_t){.gauge = 1}, NULL);
    fam.metric.ptr[0].time = TIME_T_TO_CDTIME_T(1592987320);
    fam.metric.ptr[0].interval = TIME_T_TO_CDTIME_T(10);
    uc_update(&fam);

    sd_output_register_metric(out, fam.metric.ptr);
    status = sd_output_add(out, fam.metric.ptr);
    num++;
    metric_family_metric_reset(&fam);
  }
  EXPECT_EQ_INT(ENOBUFS, status);

  /* The metric that exceeded the limit is part of the request. */
  char *got = sd_output_reset(out);
  CHECK_NOT_NULL(got);
  size_t const one = strlen(
      "{\"metric\":{\"type\":\"custom.googleapis.com/collectd/full\","
      "\"labels\":{\"num\":\"0000\"}},\"resource\":{\"type\":\"global\"},"
      "\"metricKind\":\"GAUGE\",\"valueType\":\"DOUBLE\",\"points\":[{"
      "\"interval\":{\"endTime\":\"2020-06-24T08:28:40Z\"},\"value\":{"
      "\"doubleValue\":1.0}}]},");
  size_t const frame = strlen("{\"timeSeries\":[") - strlen(",");
  EXPECT_EQ_INT((65535 - frame) / one + 1, num);
  EXPECT_EQ_INT(frame + num * one + strlen("]}"), strlen(got));

  sfree(got);
  sd_output_destroy(out);
  return 0;
}

int main(int argc, char **argv) {
  RUN_TEST(sd_format_metric_descriptor);
  RUN_TEST(sd_output_add_counter);
  RUN_TEST(sd_output_format);
  RUN_TEST(sd_output_full);

  END_TEST;
}
