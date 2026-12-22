/**
 * collectd - src/write_iotdb_test.c
 * Copyright (C) 2026       Geng Ziyan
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
 *   Geng Ziyan <3415667974 at qq.com>
 **/

#include "testing.h"

#include "write_iotdb.c" /* sic */

#define MAX_REQUESTS 16

typedef struct {
  char path[128];
  char *body;
} captured_request_t;

static captured_request_t captured_requests[MAX_REQUESTS];
static size_t captured_requests_num;
static int fake_post_status;

static void reset_requests(void) {
  for (size_t i = 0; i < captured_requests_num; i++)
    sfree(captured_requests[i].body);
  captured_requests_num = 0;
  fake_post_status = 0;
}

static int fake_post(iotdb_node_t *node, char const *path, char const *body,
                     char *errbuf, size_t errbuf_size) {
  (void)node;

  if (captured_requests_num >= MAX_REQUESTS) {
    if (errbuf_size > 0)
      ssnprintf(errbuf, errbuf_size, "too many captured requests");
    return ENOSPC;
  }

  captured_request_t *request = captured_requests + captured_requests_num;
  sstrncpy(request->path, path, sizeof(request->path));
  request->body = sstrdup(body);
  if (request->body == NULL)
    return ENOMEM;
  captured_requests_num++;

  if (fake_post_status != 0) {
    if (errbuf_size > 0)
      ssnprintf(errbuf, errbuf_size, "fake post error");
    return fake_post_status;
  }

  return 0;
}

static iotdb_node_t *make_node(bool create_tables, size_t batch_size) {
  iotdb_node_t *node = calloc(1, sizeof(*node));
  if (node == NULL)
    return NULL;

  sstrncpy(node->name, "test", sizeof(node->name));
  node->url = sstrdup("http://127.0.0.1:18080");
  node->database = sstrdup("collectd");
  node->table_prefix = sstrdup("collectd_");
  node->verify_peer = true;
  node->verify_host = true;
  node->create_tables = create_tables;
  node->batch_size = batch_size;
  node->time_precision = IOTDB_TIME_MS;
  node->time_precision_set = true;
  node->post = fake_post;
  node->reference_count = 1;

  if (node->url == NULL || node->database == NULL ||
      node->table_prefix == NULL ||
      pthread_mutex_init(&node->lock, NULL) != 0) {
    sfree(node->url);
    sfree(node->database);
    sfree(node->table_prefix);
    sfree(node);
    return NULL;
  }

  return node;
}

DEF_TEST(format_table_name) {
  struct {
    char const *prefix;
    char const *family;
    char const *want;
  } cases[] = {
      {"collectd_", "system.cpu.utilization",
       "collectd_system_cpu_utilization_8e03da5e"},
      {"collectd_", "unit.test", "collectd_unit_test_2cc8295f"},
      {"collectd_", "a.b", "collectd_a_b_108bf50c"},
      {"collectd_", "a_b", "collectd_a_b_1ba46871"},
      {"collectd_", "A.B", "collectd_a_b_54538ecc"},
      {"", "a.b", "a_b_108bf50c"},
      {NULL, "a.b", "a_b_108bf50c"},
      {"", "1.metric", "_1_metric_d9c50cb2"},
      {"My-Prefix:", "A.B", "my_prefix_a_b_54538ecc"},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    strbuf_t buf = STRBUF_CREATE;
    CHECK_ZERO(iotdb_format_table_name(&buf, cases[i].prefix, cases[i].family));
    EXPECT_EQ_STR(cases[i].want, buf.ptr);
    STRBUF_DESTROY(buf);
  }

  strbuf_t buf = STRBUF_CREATE;
  EXPECT_EQ_INT(EINVAL, iotdb_format_table_name(&buf, "collectd_", ""));
  STRBUF_DESTROY(buf);

  char long_family[101];
  memset(long_family, 'a', sizeof(long_family) - 1);
  long_family[sizeof(long_family) - 1] = '\0';

  buf = STRBUF_CREATE;
  CHECK_ZERO(iotdb_format_table_name(&buf, "collectd_", long_family));
  EXPECT_EQ_UINT64(IOTDB_TABLE_NAME_LEN, strlen(buf.ptr));
  OK1(strncmp(buf.ptr, "collectd_", strlen("collectd_")) == 0,
      "long table name keeps the prefix");
  STRBUF_DESTROY(buf);

  return 0;
}

DEF_TEST(json_string) {
  struct {
    char const *input;
    char const *want;
  } cases[] = {
      {"plain", "\"plain\""},
      {"a\"b", "\"a\\\"b\""},
      {"a\\b", "\"a\\\\b\""},
      {"a\nb", "\"a\\nb\""},
      {"a\tb", "\"a\\tb\""},
      {"a\x01"
       "b",
       "\"a\\u0001b\""},
      {"", "\"\""},
      {NULL, "\"\""},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    strbuf_t buf = STRBUF_CREATE;
    CHECK_ZERO(iotdb_json_string(&buf, cases[i].input));
    EXPECT_EQ_STR(cases[i].want, buf.ptr);
    STRBUF_DESTROY(buf);
  }

  return 0;
}

DEF_TEST(format_labels) {
  label_pair_t labels[] = {
      {"a", "1"},
      {"quote", "a\"b"},
  };
  label_set_t set = {
      .ptr = labels,
      .num = STATIC_ARRAY_SIZE(labels),
  };

  strbuf_t buf = STRBUF_CREATE;
  CHECK_ZERO(iotdb_format_labels(&buf, set, NULL));
  EXPECT_EQ_STR("{\"a\":\"1\",\"quote\":\"a\\\"b\"}", buf.ptr);
  STRBUF_DESTROY(buf);

  label_pair_t resource[] = {
      {"host.id", "id1"},
      {"host.name", "example.org"},
  };
  set = (label_set_t){
      .ptr = resource,
      .num = STATIC_ARRAY_SIZE(resource),
  };
  buf = STRBUF_CREATE;
  CHECK_ZERO(iotdb_format_labels(&buf, set, "host.name"));
  EXPECT_EQ_STR("{\"host.id\":\"id1\"}", buf.ptr);
  STRBUF_DESTROY(buf);

  set = (label_set_t){0};
  buf = STRBUF_CREATE;
  CHECK_ZERO(iotdb_format_labels(&buf, set, NULL));
  EXPECT_EQ_STR("{}", buf.ptr);
  STRBUF_DESTROY(buf);

  return 0;
}

DEF_TEST(time_precision) {
  iotdb_time_precision_t precision;
  CHECK_ZERO(iotdb_parse_time_precision("ms", &precision));
  EXPECT_EQ_INT(IOTDB_TIME_MS, precision);
  CHECK_ZERO(iotdb_parse_time_precision("MS", &precision));
  EXPECT_EQ_INT(IOTDB_TIME_MS, precision);
  CHECK_ZERO(iotdb_parse_time_precision("us", &precision));
  EXPECT_EQ_INT(IOTDB_TIME_US, precision);
  CHECK_ZERO(iotdb_parse_time_precision("ns", &precision));
  EXPECT_EQ_INT(IOTDB_TIME_NS, precision);
  EXPECT_EQ_INT(EINVAL, iotdb_parse_time_precision("s", &precision));

  cdtime_t time = TIME_T_TO_CDTIME_T(1700000000);
  EXPECT_EQ_UINT64(1700000000000ULL, iotdb_timestamp(time, IOTDB_TIME_MS));
  EXPECT_EQ_UINT64(1700000000000000ULL, iotdb_timestamp(time, IOTDB_TIME_US));
  EXPECT_EQ_UINT64(1700000000000000000ULL,
                   iotdb_timestamp(time, IOTDB_TIME_NS));

  return 0;
}

DEF_TEST(field_type) {
  iotdb_field_type_t field_type;

  CHECK_ZERO(iotdb_field_type(METRIC_TYPE_GAUGE, &field_type));
  EXPECT_EQ_INT(IOTDB_FIELD_DOUBLE, field_type);
  CHECK_ZERO(iotdb_field_type(METRIC_TYPE_COUNTER, &field_type));
  EXPECT_EQ_INT(IOTDB_FIELD_INT64, field_type);
  CHECK_ZERO(iotdb_field_type(METRIC_TYPE_COUNTER_FP, &field_type));
  EXPECT_EQ_INT(IOTDB_FIELD_DOUBLE, field_type);
  CHECK_ZERO(iotdb_field_type(METRIC_TYPE_UP_DOWN, &field_type));
  EXPECT_EQ_INT(IOTDB_FIELD_INT64, field_type);
  CHECK_ZERO(iotdb_field_type(METRIC_TYPE_UP_DOWN_FP, &field_type));
  EXPECT_EQ_INT(IOTDB_FIELD_DOUBLE, field_type);
  EXPECT_EQ_INT(EINVAL, iotdb_field_type(METRIC_TYPE_UNTYPED, &field_type));

  return 0;
}

DEF_TEST(response_code) {
  struct {
    char const *body;
    int want_status;
    long want_code;
  } cases[] = {
      {"{\"code\":200,\"message\":\"SUCCESS_STATUS\"}", 0, 200},
      {"{\"code\": 0}", 0, 0},
      {"{\"code\":500}", 0, 500},
      {"{\"message\":\"no code\"}", ENOENT, 0},
      {"{\"code\":\"bad\"}", EINVAL, 0},
      {"{\"code\":}", EINVAL, 0},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    long code = 0;
    EXPECT_EQ_INT(cases[i].want_status,
                  iotdb_response_code(cases[i].body, &code));
    if (cases[i].want_status == 0)
      EXPECT_EQ_INT(cases[i].want_code, code);
  }

  return 0;
}

DEF_TEST(write_and_flush) {
  iotdb_node_t *node = make_node(/* create_tables = */ true, 1024);
  CHECK_NOT_NULL(node);

  label_pair_t resource[] = {
      {"host.id", "id1"},
      {"host.name", "example.org"},
  };
  label_pair_t labels_one[] = {
      {"cpu", "0"},
      {"state", "user"},
  };
  label_pair_t labels_two[] = {
      {"cpu", "1"},
      {"state", "user"},
  };
  metric_t metrics[] = {
      {
          .label = {.ptr = labels_one, .num = STATIC_ARRAY_SIZE(labels_one)},
          .value = {.gauge = 42.5},
          .time = TIME_T_TO_CDTIME_T(100),
      },
      {
          .label = {.ptr = labels_two, .num = STATIC_ARRAY_SIZE(labels_two)},
          .value = {.gauge = 23.25},
          .time = TIME_T_TO_CDTIME_T(101),
      },
  };
  metric_family_t family = {
      .name = "unit.test",
      .type = METRIC_TYPE_GAUGE,
      .resource =
          {
              .ptr = resource,
              .num = STATIC_ARRAY_SIZE(resource),
          },
      .metric =
          {
              .ptr = metrics,
              .num = STATIC_ARRAY_SIZE(metrics),
          },
  };
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(metrics); i++)
    metrics[i].family = &family;

  user_data_t user_data = {
      .data = node,
  };

  CHECK_ZERO(iotdb_write(&family, &user_data));
  EXPECT_EQ_UINT64(1, captured_requests_num);
  EXPECT_EQ_STR(IOTDB_NONQUERY_PATH, captured_requests[0].path);

  strbuf_t table_name = STRBUF_CREATE;
  CHECK_ZERO(iotdb_format_table_name(&table_name, "collectd_", "unit.test"));

  strbuf_t expected = STRBUF_CREATE;
  CHECK_ZERO(strbuf_printf(
      &expected,
      "{\"database\":\"collectd\",\"sql\":\"CREATE TABLE IF NOT EXISTS %s "
      "(time TIMESTAMP TIME, host STRING TAG, resource STRING TAG, labels "
      "STRING TAG, value DOUBLE FIELD)\"}",
      table_name.ptr));
  EXPECT_EQ_STR(expected.ptr, captured_requests[0].body);
  STRBUF_DESTROY(expected);

  CHECK_ZERO(iotdb_flush(0, NULL, &user_data));
  EXPECT_EQ_UINT64(2, captured_requests_num);
  EXPECT_EQ_STR(IOTDB_INSERT_PATH, captured_requests[1].path);

  expected = STRBUF_CREATE;
  CHECK_ZERO(strbuf_printf(
      &expected,
      "{\"database\":\"collectd\",\"table\":\"%s\",\"column_names\":[\"host\","
      "\"resource\",\"labels\",\"value\"],\"column_categories\":[\"TAG\","
      "\"TAG\","
      "\"TAG\",\"FIELD\"],\"data_types\":[\"STRING\",\"STRING\",\"STRING\","
      "\"DOUBLE\"],\"timestamps\":[100000,101000],\"values\":[[\"example.org\","
      "\"{\\\"host.id\\\":\\\"id1\\\"}\",\"{\\\"cpu\\\":\\\"0\\\","
      "\\\"state\\\":"
      "\\\"user\\\"}\",42.5],[\"example.org\",\"{\\\"host.id\\\":\\\"id1\\\"}"
      "\","
      "\"{\\\"cpu\\\":\\\"1\\\",\\\"state\\\":\\\"user\\\"}\",23.25]]}",
      table_name.ptr));
  EXPECT_EQ_STR(expected.ptr, captured_requests[1].body);
  STRBUF_DESTROY(expected);

  CHECK_ZERO(iotdb_flush(0, NULL, &user_data));
  EXPECT_EQ_UINT64(2, captured_requests_num);

  iotdb_node_free(node);
  EXPECT_EQ_UINT64(2, captured_requests_num);
  STRBUF_DESTROY(table_name);
  reset_requests();

  return 0;
}

DEF_TEST(batch_flush_and_counter_clip) {
  iotdb_node_t *node =
      make_node(/* create_tables = */ false, /* batch_size = */ 1);
  CHECK_NOT_NULL(node);

  metric_t metric = {
      .value = {.counter = UINT64_MAX},
      .time = TIME_T_TO_CDTIME_T(100),
  };
  metric_family_t family = {
      .name = "unit.counter",
      .type = METRIC_TYPE_COUNTER,
      .metric =
          {
              .ptr = &metric,
              .num = 1,
          },
  };
  metric.family = &family;

  user_data_t user_data = {
      .data = node,
  };

  CHECK_ZERO(iotdb_write(&family, &user_data));
  EXPECT_EQ_UINT64(1, captured_requests_num);
  EXPECT_EQ_STR(IOTDB_INSERT_PATH, captured_requests[0].path);
  CHECK_NOT_NULL(captured_requests[0].body);
  OK1(strstr(captured_requests[0].body,
             "\"data_types\":[\"STRING\",\"STRING\",\"STRING\",\"INT64\"]") !=
          NULL,
      "integer field type");
  OK1(strstr(captured_requests[0].body, "9223372036854775807") != NULL,
      "counter value is clamped to INT64_MAX");

  iotdb_node_free(node);
  reset_requests();

  return 0;
}

DEF_TEST(skip_non_finite_values) {
  iotdb_node_t *node = make_node(/* create_tables = */ false, 1024);
  CHECK_NOT_NULL(node);

  metric_t metric = {
      .value = {.gauge = NAN},
      .time = TIME_T_TO_CDTIME_T(100),
  };
  metric_family_t family = {
      .name = "unit.nan",
      .type = METRIC_TYPE_GAUGE,
      .metric =
          {
              .ptr = &metric,
              .num = 1,
          },
  };
  metric.family = &family;

  user_data_t user_data = {
      .data = node,
  };

  CHECK_ZERO(iotdb_write(&family, &user_data));
  CHECK_ZERO(iotdb_flush(0, NULL, &user_data));
  EXPECT_EQ_UINT64(0, captured_requests_num);

  iotdb_node_free(node);
  reset_requests();

  return 0;
}

int main(void) {
  reset_requests();

  RUN_TEST(format_table_name);
  RUN_TEST(json_string);
  RUN_TEST(format_labels);
  RUN_TEST(time_precision);
  RUN_TEST(field_type);
  RUN_TEST(response_code);
  RUN_TEST(write_and_flush);
  RUN_TEST(batch_flush_and_counter_clip);
  RUN_TEST(skip_non_finite_values);

  END_TEST;
}
