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

#include "collectd.h"

#include "testing.h"
#include "utils/common/common.h" /* for STATIC_ARRAY_SIZE */
#include "utils/format_json/format_json.h"

#include <yajl/yajl_common.h>
#include <yajl/yajl_parse.h>
#if HAVE_YAJL_YAJL_VERSION_H
#include <yajl/yajl_version.h>
#endif
#if YAJL_MAJOR > 1
#define HAVE_YAJL_V2 1
#endif

typedef struct {
  label_pair_t *expected_labels;
  size_t expected_labels_num;

  label_pair_t *current_label;
} test_case_t;

#if HAVE_YAJL_V2
static int test_map_key(void *ctx, unsigned char const *key, size_t key_len)
#else
static int test_map_key(void *ctx, unsigned char const *key,
                        unsigned int key_len)
#endif
{
  test_case_t *c = ctx;
  size_t i;

  c->current_label = NULL;
  for (i = 0; i < c->expected_labels_num; i++) {
    label_pair_t *l = c->expected_labels + i;
    if ((strlen(l->name) == key_len) &&
        (strncmp(l->name, (char const *)key, key_len) == 0)) {
      c->current_label = l;
      break;
    }
  }

  return 1; /* continue */
}

static int expect_label(char const *name, char const *got, char const *want) {
  bool ok = (strcmp(got, want) == 0);
  char msg[1024];

  if (ok)
    snprintf(msg, sizeof(msg), "label[\"%s\"] = \"%s\"", name, got);
  else
    snprintf(msg, sizeof(msg), "label[\"%s\"] = \"%s\", want \"%s\"", name, got,
             want);

  OK1(ok, msg);
  return 0;
}

#if HAVE_YAJL_V2
static int test_string(void *ctx, unsigned char const *value, size_t value_len)
#else
static int test_string(void *ctx, unsigned char const *value,
                       unsigned int value_len)
#endif
{
  test_case_t *c = ctx;

  if (c->current_label != NULL) {
    label_pair_t *l = c->current_label;
    char *got;
    int status;

    got = malloc(value_len + 1);
    memmove(got, value, value_len);
    got[value_len] = 0;

    status = expect_label(l->name, got, l->value);

    free(got);

    if (status != 0)
      return 0; /* abort */
  }

  return 1; /* continue */
}

static int expect_json_labels(char *json, label_pair_t *labels,
                              size_t labels_num) {
  yajl_callbacks funcs = {
      .yajl_string = test_string,
      .yajl_map_key = test_map_key,
  };

  test_case_t c = {labels, labels_num, NULL};

  yajl_handle hndl;
#if HAVE_YAJL_V2
  CHECK_NOT_NULL(hndl = yajl_alloc(&funcs, /* alloc = */ NULL, &c));
#else
  CHECK_NOT_NULL(
      hndl = yajl_alloc(&funcs, /* config = */ NULL, /* alloc = */ NULL, &c));
#endif
  OK(yajl_parse(hndl, (unsigned char *)json, strlen(json)) == yajl_status_ok);

  yajl_free(hndl);
  return 0;
}

DEF_TEST(notification) {
  label_pair_t labels[] = {
      {"summary", "this is a \"message\""},
      {"alertname", "collectd_unit_test"},
      {"instance", "example.com"},
      {"service", "collectd"},
      {"unit", "case"},
  };

  /* 1448284606.125 ^= 1555083754651779072 */
  notification_t n = {
      .severity = NOTIF_WARNING,
      .time = 1555083754651779072ULL,
      .message = "this is a \"message\"",
      .host = "example.com",
      .plugin = "unit",
      .plugin_instance = "",
      .type = "test",
      .type_instance = "case",
      .meta = NULL,
  };

  char got[1024];
  CHECK_ZERO(format_json_notification(got, sizeof(got), &n));
  printf("got = \"%s\";\n", got);

  return expect_json_labels(got, labels, STATIC_ARRAY_SIZE(labels));
}

DEF_TEST(notification_format) {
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
                  "\"wait\",\"severity\":\"FAILURE\",\"service\":\"collectd\"},"
                  "\"annotations\":{\"summary\":\"a \\\"message\\\"\\n\"},"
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
                  "\"example.com\",\"severity\":\"WARNING\",\"service\":"
                  "\"collectd\"},\"annotations\":{\"summary\":\"\"},"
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
                              .name = "signed",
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
              "\"p\":\"ti\",\"severity\":\"OKAY\",\"service\":\"collectd\"},"
              "\"annotations\":{\"summary\":\"m\",\"string\":\"\\t\\\\\","
              "\"signed\":\"-9223372036854775808\",\"unsigned\":"
              "\"18446744073709551615\",\"double\":\"0.1\",\"true\":\"true\","
              "\"false\":\"false\",\"null string\":null,\"invalid type\":null},"
              "\"startsAt\":\"2015-11-23T13:16:46.125000000Z\"}]",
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

DEF_TEST(metric_family) {
  struct {
    char const *identity;
    metric_type_t type;
    value_t value;
    cdtime_t time;
    cdtime_t interval;
    char const *want;
  } cases[] = {
    {
        .identity = "metric_name",
        .value.gauge = 42,
        .type = METRIC_TYPE_GAUGE,
        .want = "[{\"name\":\"metric_name\",\"type\":\"GAUGE\",\"metrics\":["
                "{\"value\":\"42\"}"
                "]}]",
    },
    {
        .identity =
            "metric_with_labels{sorted=\"true\",alphabetically=\"yes\"}",
        .value.gauge = 42,
        .type = METRIC_TYPE_GAUGE,
        .want = "[{\"name\":\"metric_with_labels\",\"type\":\"GAUGE\","
                "\"metrics\":["
                "{\"labels\":{\"alphabetically\":\"yes\",\"sorted\":\"true\"}"
                ",\"value\":\"42\"}"
                "]}]",
    },
    {
        .identity = "metric_with_time",
        .value.gauge = 42,
        .type = METRIC_TYPE_GAUGE,
        .time = MS_TO_CDTIME_T(1592987324125),
        .want =
            "[{\"name\":\"metric_with_time\",\"type\":\"GAUGE\",\"metrics\":["
            "{\"timestamp_ms\":\"1592987324125\",\"value\":\"42\"}"
            "]}]",
    },
#if 0
      {
          .identity = "derive_max",
          .value.derive = INT64_MAX,
          .type = METRIC_TYPE_COUNTER,
          .want = "[{\"name\":\"derive_max\",\"type\":\"COUNTER\",\"metrics\":["
                  "{\"value\":\"9223372036854775807\"}"
                  "]}]",
      },
      {
          .identity = "derive_min",
          .value = (value_t){.derive = INT64_MIN},
          .type = METRIC_TYPE_COUNTER,
          .want = "[{\"name\":\"derive_min\",\"type\":\"COUNTER\",\"metrics\":["
                  "{\"value\":\"-9223372036854775808\"}"
                  "]}]",
      },
#endif
    {
        .identity = "counter_max",
        .value = (value_t){.counter = UINT64_MAX},
        .type = METRIC_TYPE_COUNTER,
        .want = "[{\"name\":\"counter_max\",\"type\":\"COUNTER\",\"metrics\":["
                "{\"value\":\"18446744073709551615\"}"
                "]}]",
    },
  };

  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    metric_t *m = NULL;
    CHECK_NOT_NULL(m = metric_parse_identity(cases[i].identity));

    m->family->type = cases[i].type;
    m->value = cases[i].value;
    m->time = cases[i].time;
    m->interval = cases[i].interval;

    strbuf_t buf = STRBUF_CREATE;
    CHECK_ZERO(format_json_metric_family(&buf, m->family, false));

    EXPECT_EQ_STR(cases[i].want, buf.ptr);
    STRBUF_DESTROY(buf);

    metric_family_free(m->family);
  }

  return 0;
}

DEF_TEST(metric_family_append) {
  strbuf_t buf = STRBUF_CREATE;

  metric_family_t fam = {
      .name = "first",
      .type = METRIC_TYPE_COUNTER,
  };
  metric_family_metric_append(&fam, (metric_t){
                                        .value.counter = 0,
                                    });
  metric_family_metric_append(&fam, (metric_t){
                                        .value.counter = 1,
                                    });
  CHECK_ZERO(format_json_metric_family(&buf, &fam, false));
  EXPECT_EQ_STR("[{\"name\":\"first\",\"type\":\"COUNTER\",\"metrics\":[{"
                "\"value\":\"0\"},{\"value\":\"1\"}]}]",
                buf.ptr);

  metric_family_metric_reset(&fam);

  fam = (metric_family_t){
      .name = "second",
      .type = METRIC_TYPE_GAUGE,
  };
  metric_family_metric_append(&fam, (metric_t){
                                        .value.gauge = 2,
                                    });

  CHECK_ZERO(format_json_metric_family(&buf, &fam, false));
  EXPECT_EQ_STR("[{\"name\":\"first\",\"type\":\"COUNTER\",\"metrics\":[{"
                "\"value\":\"0\"},{\"value\":\"1\"}]},{\"name\":\"second\","
                "\"type\":\"GAUGE\",\"metrics\":[{\"value\":\"2\"}]}]",
                buf.ptr);

  metric_family_metric_reset(&fam);
  STRBUF_DESTROY(buf);

  return 0;
}

DEF_TEST(metric_family_values) {
  struct {
    metric_type_t type;
    value_t value;
    char const *want_type;
    char const *want_value;
  } cases[] = {
      {METRIC_TYPE_GAUGE, {.gauge = 0.1}, "GAUGE", "0.1"},
      {METRIC_TYPE_GAUGE, {.gauge = NAN}, "GAUGE", "nan"},
      {METRIC_TYPE_GAUGE, {.gauge = INFINITY}, "GAUGE", "inf"},
      {METRIC_TYPE_COUNTER_FP, {.counter_fp = 1e300}, "COUNTER_FP", "1e+300"},
      {METRIC_TYPE_UP_DOWN,
       {.up_down = INT64_MIN},
       "UP_DOWN_COUNTER",
       "-9223372036854775808"},
      {METRIC_TYPE_UP_DOWN_FP,
       {.up_down_fp = -1.5},
       "UP_DOWN_COUNTER_FP",
       "-1.5"},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    metric_family_t fam = {
        .name = "test",
        .type = cases[i].type,
    };
    CHECK_ZERO(metric_family_append(&fam, NULL, NULL, cases[i].value, NULL));

    strbuf_t buf = STRBUF_CREATE;
    CHECK_ZERO(format_json_metric_family(&buf, &fam, false));

    char want[1024];
    ssnprintf(want, sizeof(want),
              "[{\"name\":\"test\",\"type\":\"%s\",\"metrics\":[{\"value\":"
              "\"%s\"}]}]",
              cases[i].want_type, cases[i].want_value);
    EXPECT_EQ_STR(want, buf.ptr);

    STRBUF_DESTROY(buf);
    metric_family_metric_reset(&fam);
  }

  return 0;
}

DEF_TEST(metric_family_fixed_buffer) {
  metric_family_t fam = {
      .name = "a",
      .type = METRIC_TYPE_COUNTER,
  };
  CHECK_ZERO(
      metric_family_append(&fam, NULL, NULL, (value_t){.counter = 1}, NULL));

  char const *want = "[{\"name\":\"a\",\"type\":\"COUNTER\",\"metrics\":[{"
                     "\"value\":\"1\"}]}]";
  size_t want_len = strlen(want);

  /* The buffer is not modified if the metric family does not fit. */
  char mem[128];
  memset(mem, 0, sizeof(mem));
  strbuf_t buf = STRBUF_CREATE_FIXED(mem, want_len);
  EXPECT_EQ_INT(ENOBUFS, format_json_metric_family(&buf, &fam, false));
  EXPECT_EQ_INT(0, buf.pos);

  buf = STRBUF_CREATE_FIXED(mem, want_len + 1);
  CHECK_ZERO(format_json_metric_family(&buf, &fam, false));
  EXPECT_EQ_STR(want, buf.ptr);

  EXPECT_EQ_INT(ENOBUFS, format_json_metric_family(&buf, &fam, false));
  EXPECT_EQ_STR(want, buf.ptr);
  EXPECT_EQ_INT(want_len, buf.pos);

  metric_family_metric_reset(&fam);
  return 0;
}

DEF_TEST(metric_family_error) {
  metric_family_t fam = {
      .name = "test",
      .type = METRIC_TYPE_UNTYPED,
  };
  CHECK_ZERO(metric_family_append(&fam, NULL, NULL, (value_t){0}, NULL));

  strbuf_t buf = STRBUF_CREATE;
  OK(format_json_metric_family(&buf, &fam, false) != 0);
  EXPECT_EQ_INT(0, buf.pos);
  EXPECT_EQ_INT(EINVAL, format_json_metric_family(NULL, &fam, false));
  EXPECT_EQ_INT(EINVAL, format_json_metric_family(&buf, NULL, false));

  STRBUF_DESTROY(buf);
  metric_family_metric_reset(&fam);
  return 0;
}

DEF_TEST(label_set) {
  strbuf_t buf = STRBUF_CREATE;
  CHECK_ZERO(format_json_label_set(&buf, (label_set_t){0}));
  EXPECT_EQ_STR("{}", buf.ptr);

  /* The labels are appended to the buffer. */
  label_set_t labels = {
      .ptr =
          (label_pair_t[]){
              {"empty", ""},
              {"control", "\x01\b\f\x1f\x7f"},
              {"utf8 \xe2\x82\xac", "\xf0\x9f\x98\x80"},
          },
      .num = 3,
  };
  CHECK_ZERO(format_json_label_set(&buf, labels));
  EXPECT_EQ_STR("{}{\"empty\":\"\",\"control\":\"\\u0001\\b\\f\\u001F\x7f\","
                "\"utf8 \xe2\x82\xac\":\"\xf0\x9f\x98\x80\"}",
                buf.ptr);

  STRBUF_DESTROY(buf);
  return 0;
}

DEF_TEST(open_telemetry) {
  metric_family_t *fams[2] = {
      &(metric_family_t){
          .name = "unit.tests",
          .help = "Example gauge metric",
          .unit = "1",
          .type = METRIC_TYPE_GAUGE,
      },
      &(metric_family_t){
          .name = "unit.test.count",
          .help = "Example counter metric",
          .unit = "{test}",
          .type = METRIC_TYPE_COUNTER,
      },
  };

  metric_family_resource_attribute_update(fams[0], "service.name", "unit test");
  metric_family_resource_attribute_update(fams[1], "service.name", "unit test");

  CHECK_ZERO(metric_family_append(fams[0], "metric.label", "test label",
                                  (value_t){.gauge = 42}, NULL));
  CHECK_ZERO(metric_family_append(fams[1], "metric.label", "bar",
                                  (value_t){.counter = 31337}, NULL));

  resource_metrics_set_t set = {0};
  CHECK_ZERO(resource_metrics_add(&set, fams[0]));
  CHECK_ZERO(resource_metrics_add(&set, fams[1]));

  strbuf_t buf = STRBUF_CREATE;
  CHECK_ZERO(format_json_open_telemetry(&buf, &set));

  EXPECT_EQ_STR(
      "{\"resourceMetrics\":[{\"resource\":{\"attributes\":[{\"key\":\"service."
      "name\",\"value\":{\"stringValue\":\"unit "
      "test\"}}]},\"scopeMetrics\":[{\"scope\":{\"name\":\"collectd\","
      "\"version\":\"" PACKAGE_VERSION
      "\"},\"metrics\":[{\"name\":\"unit.test.count\",\"unit\":\"{test}\","
      "\"description\":\"Example counter "
      "metric\",\"sum\":{\"dataPoints\":[{\"attributes\":[{\"key\":\"metric."
      "label\",\"value\":{\"stringValue\":\"bar\"}}],\"timeUnixNano\":0,"
      "\"asInt\":31337}],\"aggregationTemporality\":2,\"isMonotonic\":true}"
      "},{\"name\":\"unit.tests\",\"unit\":\"1\",\"description\":\"Example "
      "gauge "
      "metric\",\"gauge\":{\"dataPoints\":[{\"attributes\":[{\"key\":\"metric."
      "label\",\"value\":{\"stringValue\":\"test "
      "label\"}}],\"timeUnixNano\":0,\"asDouble\":42.0}]}}]}]}]}",
      buf.ptr);

  STRBUF_DESTROY(buf);
  resource_metrics_reset(&set);
  label_set_reset(&fams[0]->resource);
  label_set_reset(&fams[1]->resource);
  metric_family_metric_reset(fams[0]);
  metric_family_metric_reset(fams[1]);

  return 0;
}

DEF_TEST(open_telemetry_values) {
  struct {
    metric_type_t type;
    value_t value;
    char const *want;
  } cases[] = {
      {
          .type = METRIC_TYPE_GAUGE,
          .value.gauge = 1.5,
          .want = "\"gauge\":{\"dataPoints\":[{\"attributes\":[],"
                  "\"timeUnixNano\":0,\"asDouble\":1.5}]}",
      },
      {
          .type = METRIC_TYPE_GAUGE,
          .value.gauge = NAN,
          .want = "\"gauge\":{\"dataPoints\":[{\"attributes\":[],"
                  "\"timeUnixNano\":0,\"asDouble\":\"NaN\"}]}",
      },
      {
          .type = METRIC_TYPE_GAUGE,
          .value.gauge = INFINITY,
          .want = "\"gauge\":{\"dataPoints\":[{\"attributes\":[],"
                  "\"timeUnixNano\":0,\"asDouble\":\"Infinity\"}]}",
      },
      {
          .type = METRIC_TYPE_GAUGE,
          .value.gauge = -INFINITY,
          .want = "\"gauge\":{\"dataPoints\":[{\"attributes\":[],"
                  "\"timeUnixNano\":0,\"asDouble\":\"-Infinity\"}]}",
      },
      {
          .type = METRIC_TYPE_COUNTER,
          .value.counter = 42,
          .want = "\"sum\":{\"dataPoints\":[{\"attributes\":[],"
                  "\"timeUnixNano\":0,\"asInt\":42}],"
                  "\"aggregationTemporality\":2,\"isMonotonic\":true}",
      },
      {
          .type = METRIC_TYPE_COUNTER_FP,
          .value.counter_fp = 1.5,
          .want = "\"sum\":{\"dataPoints\":[{\"attributes\":[],"
                  "\"timeUnixNano\":0,\"asDouble\":1.5}],"
                  "\"aggregationTemporality\":2,\"isMonotonic\":true}",
      },
      {
          .type = METRIC_TYPE_UP_DOWN,
          .value.up_down = -42,
          .want = "\"sum\":{\"dataPoints\":[{\"attributes\":[],"
                  "\"timeUnixNano\":0,\"asInt\":-42}],"
                  "\"aggregationTemporality\":2,\"isMonotonic\":false}",
      },
      {
          .type = METRIC_TYPE_UP_DOWN_FP,
          .value.up_down_fp = 1.5,
          .want = "\"sum\":{\"dataPoints\":[{\"attributes\":[],"
                  "\"timeUnixNano\":0,\"asDouble\":1.5}],"
                  "\"aggregationTemporality\":2,\"isMonotonic\":false}",
      },
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, METRIC_TYPE_TO_STRING(cases[i].type));

    metric_family_t fam = {
        .name = "test",
        .type = cases[i].type,
    };
    CHECK_ZERO(metric_family_append(&fam, NULL, NULL, cases[i].value, NULL));

    resource_metrics_set_t set = {0};
    CHECK_ZERO(resource_metrics_add(&set, &fam));

    strbuf_t buf = STRBUF_CREATE;
    CHECK_ZERO(format_json_open_telemetry(&buf, &set));

    char want[1024];
    ssnprintf(want, sizeof(want),
              "{\"resourceMetrics\":[{\"scopeMetrics\":[{\"scope\":{\"name\":"
              "\"collectd\",\"version\":\"" PACKAGE_VERSION
              "\"},\"metrics\":[{\"name\":\"test\",%s}]}]}]}",
              cases[i].want);
    EXPECT_EQ_STR(want, buf.ptr);

    STRBUF_DESTROY(buf);
    resource_metrics_reset(&set);
    metric_family_metric_reset(&fam);
  }

  return 0;
}

DEF_TEST(open_telemetry_error) {
  /* Untyped metrics cannot be represented in OTLP. */
  metric_family_t fam = {
      .name = "test",
      .type = METRIC_TYPE_UNTYPED,
  };
  CHECK_ZERO(metric_family_append(&fam, NULL, NULL, (value_t){0}, NULL));

  resource_metrics_set_t set = {0};
  CHECK_ZERO(resource_metrics_add(&set, &fam));

  strbuf_t buf = STRBUF_CREATE;
  EXPECT_EQ_INT(EINVAL, format_json_open_telemetry(&buf, &set));
  EXPECT_EQ_INT(0, buf.pos);

  STRBUF_DESTROY(buf);
  resource_metrics_reset(&set);
  metric_family_metric_reset(&fam);
  return 0;
}

DEF_TEST(open_telemetry_fixed_buffer) {
  /* A set without metrics is a valid request, too. */
  resource_metrics_set_t set = {0};
  char const *want = "{\"resourceMetrics\":[]}";

  char mem[64];
  memset(mem, 0, sizeof(mem));
  strbuf_t buf = STRBUF_CREATE_FIXED(mem, strlen(want));
  EXPECT_EQ_INT(ENOBUFS, format_json_open_telemetry(&buf, &set));
  EXPECT_EQ_INT(0, buf.pos);

  buf = STRBUF_CREATE_FIXED(mem, strlen(want) + 1);
  CHECK_ZERO(format_json_open_telemetry(&buf, &set));
  EXPECT_EQ_STR(want, buf.ptr);

  /* Appending to a request is not supported. */
  EXPECT_EQ_INT(EINVAL, format_json_open_telemetry(&buf, &set));
  EXPECT_EQ_STR(want, buf.ptr);
  return 0;
}

DEF_TEST(format_json_metric_identity) {
  struct {
    char *name;
    label_pair_t *labels;
    size_t labels_num;
    label_pair_t *rattr;
    size_t rattr_num;
    char const *want;
  } cases[] = {
      {
          .name = "metric_without_labels",
          .want = "{\"name\":\"metric_without_labels\"}",
      },
      {
          .name = "metric_with_labels",
          .labels =
              (label_pair_t[]){
                  {"sorted", "yes"},
                  {"alphabetically", "true"},
              },
          .labels_num = 2,
          .want = "{\"name\":\"metric_with_labels\",\"labels\":{"
                  "\"alphabetically\":\"true\",\"sorted\":\"yes\"}}",
      },
      {
          .name = "escape_sequences",
          .labels =
              (label_pair_t[]){
                  {"newline", "\n"},
                  {"quote", "\""},
                  {"tab", "\t"},
                  {"cardridge_return", "\r"},
              },
          .labels_num = 4,
          .want =
              "{\"name\":\"escape_sequences\",\"labels\":{\"cardridge_return\":"
              "\"\\r\",\"newline\":\"\\n\",\"quote\":\"\\\"\",\"tab\":\"\\t\"}"
              "}",
      },
      {
          .name = "metric_with_resource",
          .rattr =
              (label_pair_t[]){
                  {"host.name", "example.com"},
              },
          .rattr_num = 1,
          .want = "{\"name\":\"metric_with_resource\",\"resource\":{\"host."
                  "name\":\"example.com\"}}",
      },
      {
          .name = "metric_with_resource_and_labels",
          .rattr =
              (label_pair_t[]){
                  {"omega", "always"},
                  {"alpha", "resources"},
              },
          .rattr_num = 2,
          .labels =
              (label_pair_t[]){
                  {"gamma", "first"},
                  {"beta", "come"},
              },
          .labels_num = 2,
          .want = "{\"name\":\"metric_with_resource_and_labels\",\"resource\":{"
                  "\"alpha\":\"resources\",\"omega\":\"always\"},\"labels\":{"
                  "\"beta\":\"come\",\"gamma\":\"first\"}}",
      },
      {
          .name = "complex_names.are.quoted",
          .rattr =
              (label_pair_t[]){
                  {"with space", "gets quotes"},
              },
          .rattr_num = 1,
          .labels =
              (label_pair_t[]){
                  {"and \"quotes\" are", "escaped"},
              },
          .labels_num = 1,
          .want = "{\"name\":\"complex_names.are.quoted\",\"resource\":{\"with "
                  "space\":\"gets quotes\"},\"labels\":{\"and \\\"quotes\\\" "
                  "are\":\"escaped\"}}",
      },
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].name);

    metric_family_t fam = {
        .name = cases[i].name,
        .type = METRIC_TYPE_UNTYPED,
    };
    metric_t m = {
        .family = &fam,
    };
    for (size_t j = 0; j < cases[i].labels_num; j++) {
      CHECK_ZERO(metric_label_set(&m, cases[i].labels[j].name,
                                  cases[i].labels[j].value));
    }
    for (size_t j = 0; j < cases[i].rattr_num; j++) {
      CHECK_ZERO(metric_family_resource_attribute_update(
          &fam, cases[i].rattr[j].name, cases[i].rattr[j].value));
    }

    strbuf_t buf = STRBUF_CREATE;
    CHECK_ZERO(format_json_metric_identity(&buf, &m));

    EXPECT_EQ_STR(cases[i].want, buf.ptr);

    STRBUF_DESTROY(buf);
    metric_family_metric_reset(&fam);
    label_set_reset(&fam.resource);
    metric_reset(&m);
  }

  return 0;
}

int main(void) {
  RUN_TEST(notification);
  RUN_TEST(notification_format);
  RUN_TEST(metric_family);
  RUN_TEST(metric_family_append);
  RUN_TEST(metric_family_values);
  RUN_TEST(metric_family_fixed_buffer);
  RUN_TEST(metric_family_error);
  RUN_TEST(label_set);
  RUN_TEST(open_telemetry);
  RUN_TEST(open_telemetry_values);
  RUN_TEST(open_telemetry_error);
  RUN_TEST(open_telemetry_fixed_buffer);
  RUN_TEST(format_json_metric_identity);

  END_TEST;
}
