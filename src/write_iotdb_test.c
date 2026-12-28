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

#include "daemon/plugin.h"
#include "utils/common/common.h"

static int fake_plugin_register_write(char const *name, plugin_write_cb cb,
                                      user_data_t const *user_data);
static int fake_plugin_register_flush(char const *name, plugin_flush_cb cb,
                                      user_data_t const *user_data);
static int fake_plugin_register_complex_read(char const *group,
                                             char const *name,
                                             plugin_read_cb cb,
                                             cdtime_t interval,
                                             user_data_t const *user_data);
static int fake_plugin_unregister_read(char const *name);
static int fake_plugin_unregister_write(char const *name);
static int fake_plugin_unregister_flush(char const *name);

#define plugin_register_complex_read fake_plugin_register_complex_read
#define plugin_unregister_read fake_plugin_unregister_read
#define plugin_register_write fake_plugin_register_write
#define plugin_register_flush fake_plugin_register_flush
#define plugin_unregister_write fake_plugin_unregister_write
#define plugin_unregister_flush fake_plugin_unregister_flush

#include "write_iotdb.c" /* sic */

#define MAX_REQUESTS 32
#define MAX_FAKE_CALLBACKS 8

typedef struct {
  char path[128];
  char *body;
} captured_request_t;

typedef struct {
  bool used;
  char name[IOTDB_CALLBACK_NAME_LEN];
  user_data_t user_data;
} fake_callback_t;

static captured_request_t captured_requests[MAX_REQUESTS];
static size_t captured_requests_num;
static int fake_post_status;
static char fake_fail_table[IOTDB_CALLBACK_NAME_LEN];
static fake_callback_t fake_write_callbacks[MAX_FAKE_CALLBACKS];
static fake_callback_t fake_flush_callbacks[MAX_FAKE_CALLBACKS];
static int fake_register_write_status;
static int fake_register_flush_status;
static fake_callback_t fake_read_callbacks[MAX_FAKE_CALLBACKS];
static int fake_register_read_status;
static plugin_read_cb fake_read_cb;
static plugin_flush_cb fake_flush_cb;
static cdtime_t fake_read_interval;
static cdtime_t fake_auto_flush_interval;

static void reset_requests(void) {
  for (size_t i = 0; i < captured_requests_num; i++)
    sfree(captured_requests[i].body);
  captured_requests_num = 0;
  fake_post_status = 0;
  memset(fake_fail_table, 0, sizeof(fake_fail_table));
}

static size_t active_fake_callbacks(fake_callback_t const *callbacks) {
  size_t active = 0;
  for (size_t i = 0; i < MAX_FAKE_CALLBACKS; i++) {
    if (callbacks[i].used)
      active++;
  }
  return active;
}

static int store_fake_callback(fake_callback_t *callbacks, char const *name,
                               user_data_t const *user_data, int status) {
  for (size_t i = 0; status == 0 && i < MAX_FAKE_CALLBACKS; i++) {
    if (callbacks[i].used)
      continue;
    sstrncpy(callbacks[i].name, name, sizeof(callbacks[i].name));
    callbacks[i].user_data = *user_data;
    callbacks[i].used = true;
    return 0;
  }
  if (user_data->free_func != NULL)
    user_data->free_func(user_data->data);
  return status != 0 ? status : ENOSPC;
}

static int remove_fake_callback(fake_callback_t *callbacks, char const *name) {
  for (size_t i = 0; i < MAX_FAKE_CALLBACKS; i++) {
    if (!callbacks[i].used || strcmp(callbacks[i].name, name) != 0)
      continue;

    user_data_t user_data = callbacks[i].user_data;
    memset(callbacks + i, 0, sizeof(callbacks[i]));
    if (user_data.free_func != NULL)
      user_data.free_func(user_data.data);
    return 0;
  }
  return ENOENT;
}

static int fake_plugin_register_write(char const *name,
                                      __attribute__((unused))
                                      plugin_write_cb cb,
                                      user_data_t const *user_data) {
  return store_fake_callback(fake_write_callbacks, name, user_data,
                             fake_register_write_status);
}

static int fake_plugin_register_flush(char const *name, plugin_flush_cb cb,
                                      user_data_t const *user_data) {
  fake_auto_flush_interval = plugin_get_ctx().flush_interval;
  fake_flush_cb = cb;
  return store_fake_callback(fake_flush_callbacks, name, user_data,
                             fake_register_flush_status);
}

static int fake_plugin_register_complex_read(
    __attribute__((unused)) char const *group, char const *name,
    plugin_read_cb cb, cdtime_t interval, user_data_t const *user_data) {
  fake_read_cb = cb;
  fake_read_interval = interval;
  return store_fake_callback(fake_read_callbacks, name, user_data,
                             fake_register_read_status);
}

static int fake_plugin_unregister_read(char const *name) {
  return remove_fake_callback(fake_read_callbacks, name);
}

static int fake_plugin_unregister_write(char const *name) {
  return remove_fake_callback(fake_write_callbacks, name);
}

static int fake_plugin_unregister_flush(char const *name) {
  return remove_fake_callback(fake_flush_callbacks, name);
}

static void reset_fake_registrations(void) {
  fake_callback_t *sets[] = {fake_read_callbacks, fake_write_callbacks,
                             fake_flush_callbacks};
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(sets); i++)
    for (size_t j = 0; j < MAX_FAKE_CALLBACKS; j++)
      if (sets[i][j].used)
        remove_fake_callback(sets[i], sets[i][j].name);
  fake_register_write_status = 0;
  fake_register_flush_status = 0;
  fake_register_read_status = 0;
  fake_read_cb = NULL;
  fake_flush_cb = NULL;
  fake_read_interval = 0;
  fake_auto_flush_interval = 0;
}

static void reset_config_test_state(void) {
  iotdb_unregister_all_nodes();
  reset_fake_registrations();
  reset_requests();
}

static int fake_post(__attribute__((unused)) iotdb_node_t *node,
                     char const *path, char const *body, char *errbuf,
                     size_t errbuf_size) {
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

  int status = fake_post_status;
  if (status == 0 && fake_fail_table[0] != '\0' &&
      strstr(body, fake_fail_table) != NULL)
    status = EIO;

  if (status != 0) {
    if (errbuf_size > 0)
      ssnprintf(errbuf, errbuf_size, "fake post error");
    return status;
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
      node->table_prefix == NULL) {
    sfree(node->url);
    sfree(node->database);
    sfree(node->table_prefix);
    sfree(node);
    return NULL;
  }
  if (pthread_mutex_init(&node->lock, NULL) != 0) {
    sfree(node->url);
    sfree(node->database);
    sfree(node->table_prefix);
    sfree(node);
    return NULL;
  }
  if (pthread_mutex_init(&node->flush_lock, NULL) != 0) {
    pthread_mutex_destroy(&node->lock);
    sfree(node->url);
    sfree(node->database);
    sfree(node->table_prefix);
    sfree(node);
    return NULL;
  }
  if (pthread_cond_init(&node->flush_cond, NULL) != 0) {
    pthread_mutex_destroy(&node->flush_lock);
    pthread_mutex_destroy(&node->lock);
    sfree(node->url);
    sfree(node->database);
    sfree(node->table_prefix);
    sfree(node);
    return NULL;
  }

  return node;
}

static int config_node_with_option(char const *name, char const *url,
                                   oconfig_item_t const *option) {
  oconfig_value_t name_value = {
      .type = OCONFIG_TYPE_STRING,
      .value.string = (char *)name,
  };
  oconfig_value_t url_value = {
      .type = OCONFIG_TYPE_STRING,
      .value.string = (char *)url,
  };
  oconfig_value_t database_value = {
      .type = OCONFIG_TYPE_STRING,
      .value.string = "collectd",
  };
  oconfig_value_t precision_value = {
      .type = OCONFIG_TYPE_STRING,
      .value.string = "ms",
  };
  oconfig_item_t children[] = {
      {.key = "URL", .values = &url_value, .values_num = 1},
      {.key = "Database", .values = &database_value, .values_num = 1},
      {.key = "TimestampPrecision",
       .values = &precision_value,
       .values_num = 1},
      {0},
  };
  if (option != NULL)
    children[3] = *option;
  oconfig_item_t node = {
      .key = "Node",
      .values = &name_value,
      .values_num = 1,
      .children = children,
      .children_num = STATIC_ARRAY_SIZE(children) - (option == NULL),
  };
  oconfig_item_t root_children[] = {node};
  oconfig_item_t root = {
      .key = "Plugin",
      .children = root_children,
      .children_num = STATIC_ARRAY_SIZE(root_children),
  };

  return iotdb_config(&root);
}

static int config_single_node(char const *name) {
  return config_node_with_option(name, "http://127.0.0.1:18080", NULL);
}

static int write_gauge(size_t index, char *name) {
  metric_t metric = {.value.gauge = 1.5, .time = cdtime()};
  metric_family_t family = {
      .name = name,
      .type = METRIC_TYPE_GAUGE,
      .metric = {.ptr = &metric, .num = 1},
  };
  metric.family = &family;
  return iotdb_write(&family, &fake_write_callbacks[index].user_data);
}

DEF_TEST(format_table_name) {
  char long_family[101];
  memset(long_family, 'a', sizeof(long_family) - 1);
  long_family[sizeof(long_family) - 1] = '\0';

  struct {
    char const *prefix;
    char const *family;
    char const *want;
    int want_ret;
  } cases[] = {
      {"collectd_", "system.cpu.utilization",
       "collectd_system_cpu_utilization_8e03da5e", 0},
      {"collectd_", "unit.test", "collectd_unit_test_2cc8295f", 0},
      {"collectd_", "a.b", "collectd_a_b_108bf50c", 0},
      {"collectd_", "a_b", "collectd_a_b_1ba46871", 0},
      {"collectd_", "A.B", "collectd_a_b_54538ecc", 0},
      {"", "a.b", "a_b_108bf50c", 0},
      {NULL, "a.b", "a_b_108bf50c", 0},
      {"", "1.metric", "_1_metric_d9c50cb2", 0},
      {"My-Prefix:", "A.B", "my_prefix_a_b_54538ecc", 0},
      {"collectd_", "", NULL, EINVAL},
      {"collectd_", long_family,
       "collectd_aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa_0a0bb1d9", 0},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    strbuf_t buf = STRBUF_CREATE;
    int status =
        iotdb_format_table_name(&buf, cases[i].prefix, cases[i].family);
    EXPECT_EQ_INT(cases[i].want_ret, status);
    if (status == 0)
      EXPECT_EQ_STR(cases[i].want, buf.ptr);
    STRBUF_DESTROY(buf);
  }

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
      {"{\"code\" : 500, \"message\":\"x\"}", 0, 500},
      {"{\"code\":500}", 0, 500},
      {"{\"code\": -1 \n}", 0, -1},
      {"{\"code\": 200 \t, \"message\":\"ok\"}", 0, 200},
      {"{\"message\":{\"code\":200},\"code\":500}", 0, 500},
      {"{\"code\":200.5}", EINVAL, 0},
      {"{\"code\":200e3}", EINVAL, 0},
      {"{\"code\":200abc}", EINVAL, 0},
      {"{\"code\":200 \t.5}", EINVAL, 0},
      {"{\"code\":0200}", EINVAL, 0},
      {"{\"code\":-01}", EINVAL, 0},
      {"{\"code\":99999999999999999999999999999999}", EINVAL, 0},
      {"{\"code\":-99999999999999999999999999999999}", EINVAL, 0},
      {"{\"message\":{\"code\":200}}", ENOENT, 0},
      {"{\"message\":\"\\\"code\\\":200,\"}", ENOENT, 0},
      {"{\"message\":\"no code\"}", ENOENT, 0},
      {"{\"code\":\"bad\"}", EINVAL, 0},
      {"{\"code\":}", EINVAL, 0},
      {"{\"code\":200,}", EINVAL, 0},
      {"{\"code\":200} trailing", EINVAL, 0},
      {"{\"code\":200,\"code\":500}", EINVAL, 0},
      {"{\"code\":200,\"message\":falsex}", EINVAL, 0},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    long code = 0;
    EXPECT_EQ_INT(
        cases[i].want_status,
        iotdb_response_code(cases[i].body, strlen(cases[i].body), &code));
    if (cases[i].want_status == 0)
      EXPECT_EQ_INT(cases[i].want_code, code);
  }

  char embedded_nul[] = "{\"code\":200}\0trailing";
  long code = 0;
  EXPECT_EQ_INT(EINVAL, iotdb_response_code(embedded_nul,
                                            sizeof(embedded_nul) - 1, &code));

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

DEF_TEST(retry_failed_table_creation) {
  iotdb_node_t *node =
      make_node(/* create_tables = */ true, /* batch_size = */ 1024);
  CHECK_NOT_NULL(node);

  metric_t metric = {
      .value = {.gauge = 12.5},
      .time = TIME_T_TO_CDTIME_T(100),
  };
  metric_family_t family = {
      .name = "unit.create_retry",
      .type = METRIC_TYPE_GAUGE,
      .metric = {.ptr = &metric, .num = 1},
  };
  metric.family = &family;
  user_data_t user_data = {.data = node};

  fake_post_status = EIO;
  EXPECT_EQ_INT(EIO, iotdb_write(&family, &user_data));
  EXPECT_EQ_UINT64(1, captured_requests_num);
  EXPECT_EQ_STR(IOTDB_NONQUERY_PATH, captured_requests[0].path);
  EXPECT_EQ_UINT64(1, node->buffered_rows);
  EXPECT_EQ_UINT64(1, node->tables[0].rows_num);
  OK1(!node->tables[0].created, "table creation remains pending");

  fake_post_status = 0;
  CHECK_ZERO(iotdb_flush(0, NULL, &user_data));
  EXPECT_EQ_UINT64(3, captured_requests_num);
  EXPECT_EQ_STR(IOTDB_NONQUERY_PATH, captured_requests[1].path);
  EXPECT_EQ_STR(IOTDB_INSERT_PATH, captured_requests[2].path);
  EXPECT_EQ_UINT64(0, node->buffered_rows);
  OK1(node->tables[0].created, "table creation succeeds on retry");

  iotdb_node_free(node);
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

DEF_TEST(retry_failed_batch) {
  iotdb_node_t *node =
      make_node(/* create_tables = */ false, /* batch_size = */ 1);
  CHECK_NOT_NULL(node);

  metric_t metric = {
      .value = {.gauge = 12.5},
      .time = TIME_T_TO_CDTIME_T(100),
  };
  metric_family_t family = {
      .name = "unit.retry",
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

  fake_post_status = EIO;
  EXPECT_EQ_INT(EIO, iotdb_write(&family, &user_data));
  EXPECT_EQ_UINT64(1, captured_requests_num);
  EXPECT_EQ_UINT64(1, node->buffered_rows);
  EXPECT_EQ_UINT64(1, node->tables[0].rows_num);

  /* A failed retry must not append another copy of the metric or grow the
   * buffer past BatchSize; the new metric is dropped and counted. */
  EXPECT_EQ_INT(EIO, iotdb_write(&family, &user_data));
  EXPECT_EQ_UINT64(2, captured_requests_num);
  EXPECT_EQ_UINT64(1, node->buffered_rows);
  EXPECT_EQ_UINT64(1, node->tables[0].rows_num);
  EXPECT_EQ_UINT64(1, node->tables[0].dropped_metrics);

  fake_post_status = 0;
  CHECK_ZERO(iotdb_flush(0, NULL, &user_data));
  EXPECT_EQ_UINT64(3, captured_requests_num);
  EXPECT_EQ_UINT64(0, node->buffered_rows);
  EXPECT_EQ_UINT64(0, node->tables[0].rows_num);
  EXPECT_EQ_UINT64(1, node->tables[0].dropped_metrics);

  iotdb_node_free(node);
  reset_requests();

  return 0;
}

DEF_TEST(flush_failure_retries_on_next_timer) {
  reset_requests();
  iotdb_node_t *node =
      make_node(/* create_tables = */ false, /* batch_size = */ 1024);
  CHECK_NOT_NULL(node);
  node->flush_timeout = TIME_T_TO_CDTIME_T(60);

  metric_t metric = {
      .value = {.gauge = 1.5},
      .time = TIME_T_TO_CDTIME_T(100),
  };
  metric_family_t family = {
      .name = "unit.flush_retry",
      .type = METRIC_TYPE_GAUGE,
      .metric = {.ptr = &metric, .num = 1},
  };
  metric.family = &family;
  user_data_t user_data = {.data = node};
  cdtime_t before = cdtime_mock;

  CHECK_ZERO(iotdb_write(&family, &user_data));
  cdtime_mock += node->flush_timeout;
  fake_post_status = EIO;
  EXPECT_EQ_INT(EIO, iotdb_flush(node->flush_timeout, NULL, &user_data));
  EXPECT_EQ_UINT64(1, node->buffered_rows);
  EXPECT_EQ_UINT64(1, captured_requests_num);

  /* A failed flush must not restart FlushTimeout for retained rows. */
  fake_post_status = 0;
  cdtime_mock += TIME_T_TO_CDTIME_T(1);
  EXPECT_EQ_INT(0, iotdb_flush(node->flush_timeout, NULL, &user_data));
  EXPECT_EQ_UINT64(0, node->buffered_rows);
  EXPECT_EQ_UINT64(2, captured_requests_num);

  cdtime_mock = before;
  iotdb_node_free(node);
  reset_requests();
  return 0;
}

DEF_TEST(insecure_http) {
  struct {
    char *url;
    char *user;
    bool want;
  } cases[] = {
      {"http://db.example.com", "test", true},
      {"HTTP://db.example.com", "test", true},
      {"https://db.example.com", "test", false},
      {"http://db.example.com", NULL, false},
      {"http://localhost", "test", false},
      {"http://127.0.0.1", "test", false},
      {"ftp://db.example.com", "test", false},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    iotdb_node_t node = {
        .url = cases[i].url,
        .user = cases[i].user,
    };
    EXPECT_EQ_INT(cases[i].want, iotdb_insecure_http(&node));
  }

  return 0;
}

DEF_TEST(config_url) {
  struct {
    char const *url;
    bool authenticated;
    int want_status;
  } cases[] = {
      {"http://localhost", true, 0},
      {"HTTP://LocalHost:18080/base/", true, 0},
      {"http://127.0.0.1:18080", true, 0},
      {"https://[::1]/base/", true, 0},
      {"http://db.example.com", true, 0},
      {"http://db.example.com", false, 0},
      {"http://user:pass@db.example.com", false, EINVAL},
      {"https://user:pass@db.example.com", true, EINVAL},
      {"http://db.example.com/path@name", false, 0},
      {"https://db.example.com", true, 0},
      {"ftp://localhost", false, EINVAL},
  };
  oconfig_value_t user = {.type = OCONFIG_TYPE_STRING, .value.string = "test"};
  oconfig_item_t option = {.key = "User", .values = &user, .values_num = 1};

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    EXPECT_EQ_INT(
        cases[i].want_status,
        config_node_with_option("node", cases[i].url,
                                cases[i].authenticated ? &option : NULL));
    reset_config_test_state();
  }

  CHECK_ZERO(
      config_node_with_option("node", "HTTP://LocalHost:18080/base/", &option));
  EXPECT_EQ_STR("HTTP://LocalHost:18080/base", iotdb_configured_nodes[0]->url);
  reset_config_test_state();
  return 0;
}

DEF_TEST(config_timeout) {
  plugin_ctx_t saved =
      plugin_set_ctx((plugin_ctx_t){.interval = MS_TO_CDTIME_T(1500)});
  CHECK_ZERO(config_single_node("node"));
  EXPECT_EQ_UINT64(MS_TO_CDTIME_T(1500), fake_read_interval);
  plugin_set_ctx(saved);
  EXPECT_EQ_INT(1500, iotdb_timeout_ms(iotdb_configured_nodes[0]));
  reset_config_test_state();

  oconfig_value_t value = {.type = OCONFIG_TYPE_NUMBER, .value.number = 0};
  oconfig_item_t option = {.key = "Timeout", .values = &value, .values_num = 1};
  CHECK_ZERO(config_node_with_option("node", "https://db", &option));
  EXPECT_EQ_INT(0, iotdb_timeout_ms(iotdb_configured_nodes[0]));
  reset_config_test_state();

  value.value.number = 1001;
  CHECK_ZERO(config_node_with_option("node", "https://db", &option));
  EXPECT_EQ_INT(1001, iotdb_timeout_ms(iotdb_configured_nodes[0]));
  reset_config_test_state();

  value.value.number = -1;
  EXPECT_EQ_INT(EINVAL, config_node_with_option("node", "https://db", &option));
  reset_config_test_state();
  return 0;
}

DEF_TEST(config_duplicate_node_name) {
  reset_config_test_state();
  CHECK_ZERO(config_single_node("node-a"));
  EXPECT_EQ_UINT64(1, active_fake_callbacks(fake_write_callbacks));
  EXPECT_EQ_UINT64(1, active_fake_callbacks(fake_flush_callbacks));
  EXPECT_EQ_UINT64(1, active_fake_callbacks(fake_read_callbacks));

  /* The core may defer releasing a removed reader until heap cleanup. */
  user_data_t deferred = fake_read_callbacks[0].user_data;
  fake_read_callbacks[0].user_data.free_func = NULL;
  EXPECT_EQ_INT(EEXIST, config_single_node("NODE-A"));
  EXPECT_EQ_UINT64(0, active_fake_callbacks(fake_write_callbacks));
  EXPECT_EQ_UINT64(0, active_fake_callbacks(fake_flush_callbacks));
  EXPECT_EQ_UINT64(0, active_fake_callbacks(fake_read_callbacks));
  EXPECT_EQ_UINT64(0, iotdb_configured_nodes_num);
  iotdb_node_t *node = deferred.data;
  EXPECT_EQ_INT(1, node->reference_count);
  deferred.free_func(deferred.data);

  reset_config_test_state();
  return 0;
}

DEF_TEST(config_registration_failure) {
  plugin_ctx_t ctx = {.interval = TIME_T_TO_CDTIME_T(10),
                      .flush_interval = TIME_T_TO_CDTIME_T(3)};
  plugin_ctx_t saved = plugin_set_ctx(ctx);
  int *errors[] = {&fake_register_write_status, &fake_register_flush_status,
                   &fake_register_read_status};
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(errors); i++) {
    reset_config_test_state();
    CHECK_ZERO(config_single_node("first"));
    /* A pre-existing reader must survive a registration failure. */
    CHECK_ZERO(store_fake_callback(fake_read_callbacks, "write_iotdb/second",
                                   &(user_data_t){0}, 0));
    *errors[i] = EEXIST;
    EXPECT_EQ_INT(EEXIST, config_single_node("second"));
    EXPECT_EQ_UINT64(0, active_fake_callbacks(fake_write_callbacks));
    EXPECT_EQ_UINT64(0, active_fake_callbacks(fake_flush_callbacks));
    EXPECT_EQ_UINT64(1, active_fake_callbacks(fake_read_callbacks));
    CHECK_ZERO(fake_plugin_unregister_read("write_iotdb/second"));
    EXPECT_EQ_UINT64(0, iotdb_configured_nodes_num);
    EXPECT_EQ_UINT64(ctx.flush_interval, plugin_get_ctx().flush_interval);
  }
  plugin_set_ctx(saved);
  reset_config_test_state();
  return 0;
}

DEF_TEST(config_rollback_on_node_error) {
  reset_config_test_state();

  oconfig_value_t first_name = {
      .type = OCONFIG_TYPE_STRING,
      .value.string = "node-one",
  };
  oconfig_value_t first_url = {
      .type = OCONFIG_TYPE_STRING,
      .value.string = "http://127.0.0.1:18080",
  };
  oconfig_value_t first_database = {
      .type = OCONFIG_TYPE_STRING,
      .value.string = "collectd",
  };
  oconfig_value_t first_precision = {
      .type = OCONFIG_TYPE_STRING,
      .value.string = "ms",
  };
  oconfig_item_t first_children[] = {
      {.key = "URL", .values = &first_url, .values_num = 1},
      {.key = "Database", .values = &first_database, .values_num = 1},
      {.key = "TimestampPrecision",
       .values = &first_precision,
       .values_num = 1},
  };
  oconfig_item_t first_node = {
      .key = "Node",
      .values = &first_name,
      .values_num = 1,
      .children = first_children,
      .children_num = STATIC_ARRAY_SIZE(first_children),
  };

  oconfig_value_t second_name = {
      .type = OCONFIG_TYPE_STRING,
      .value.string = "node-two",
  };
  oconfig_value_t second_database = {
      .type = OCONFIG_TYPE_STRING,
      .value.string = "collectd",
  };
  oconfig_value_t second_precision = {
      .type = OCONFIG_TYPE_STRING,
      .value.string = "ms",
  };
  oconfig_item_t second_children[] = {
      {.key = "Database", .values = &second_database, .values_num = 1},
      {.key = "TimestampPrecision",
       .values = &second_precision,
       .values_num = 1},
  };
  oconfig_item_t second_node = {
      .key = "Node",
      .values = &second_name,
      .values_num = 1,
      .children = second_children,
      .children_num = STATIC_ARRAY_SIZE(second_children),
  };

  oconfig_item_t root_children[] = {first_node, second_node};
  oconfig_item_t root = {
      .key = "Plugin",
      .children = root_children,
      .children_num = STATIC_ARRAY_SIZE(root_children),
  };

  EXPECT_EQ_INT(EINVAL, iotdb_config(&root));
  EXPECT_EQ_UINT64(0, active_fake_callbacks(fake_write_callbacks));
  EXPECT_EQ_UINT64(0, active_fake_callbacks(fake_flush_callbacks));
  EXPECT_EQ_UINT64(0, active_fake_callbacks(fake_read_callbacks));
  EXPECT_EQ_UINT64(0, iotdb_configured_nodes_num);

  reset_config_test_state();
  return 0;
}

DEF_TEST(periodic_flush) {
  reset_config_test_state();
  plugin_ctx_t ctx = {.interval = TIME_T_TO_CDTIME_T(10),
                      .flush_interval = TIME_T_TO_CDTIME_T(2),
                      .flush_timeout = TIME_T_TO_CDTIME_T(4)};
  plugin_ctx_t saved = plugin_set_ctx(ctx);
  CHECK_ZERO(config_single_node("node"));
  EXPECT_EQ_UINT64(ctx.flush_interval, plugin_get_ctx().flush_interval);
  EXPECT_EQ_UINT64(ctx.flush_timeout, plugin_get_ctx().flush_timeout);
  EXPECT_EQ_UINT64(0, fake_auto_flush_interval);
  EXPECT_EQ_UINT64(ctx.flush_interval, fake_read_interval);
  plugin_set_ctx(saved);

  iotdb_node_t *node = iotdb_configured_nodes[0];
  node->post = fake_post;
  node->create_tables = false;
  cdtime_t before = cdtime_mock;
  CHECK_ZERO(write_gauge(0, "failed"));
  CHECK_ZERO(write_gauge(0, "healthy"));
  sstrncpy(fake_fail_table, node->tables[0].name, sizeof(fake_fail_table));

  cdtime_mock += fake_read_interval;
  CHECK_ZERO(fake_read_cb(&fake_read_callbacks[0].user_data));
  OK1(node->flush_requested,
      "periodic read callback only wakes the flush worker");
  node->flush_requested = false;
  EXPECT_EQ_UINT64(0, captured_requests_num);
  CHECK_ZERO(iotdb_flush(node->flush_timeout, NULL,
                         &fake_read_callbacks[0].user_data));
  EXPECT_EQ_UINT64(0, captured_requests_num);

  cdtime_mock += fake_read_interval;
  CHECK_ZERO(fake_read_cb(&fake_read_callbacks[0].user_data));
  node->flush_requested = false;
  /* Simulate the node's worker processing the scheduled flush. */
  (void)iotdb_flush(node->flush_timeout, NULL,
                    &fake_read_callbacks[0].user_data);
  EXPECT_EQ_UINT64(2, captured_requests_num);
  EXPECT_EQ_UINT64(1, node->tables[0].rows_num);
  EXPECT_EQ_UINT64(0, node->tables[1].rows_num);

  CHECK_ZERO(write_gauge(0, "healthy"));
  cdtime_mock += ctx.flush_timeout;
  CHECK_ZERO(fake_read_cb(&fake_read_callbacks[0].user_data));
  EXPECT_EQ_UINT64(2, captured_requests_num);
  node->flush_requested = false;
  (void)iotdb_flush(node->flush_timeout, NULL,
                    &fake_read_callbacks[0].user_data);
  EXPECT_EQ_UINT64(4, captured_requests_num);
  EXPECT_EQ_UINT64(0, node->tables[1].rows_num);
  EXPECT_EQ_INT(EIO,
                fake_flush_cb(0, NULL, &fake_flush_callbacks[0].user_data));
  EXPECT_EQ_UINT64(1, node->buffered_rows);

  /* The final attempt can recover, even before FlushTimeout elapses. */
  fake_fail_table[0] = '\0';
  CHECK_ZERO(iotdb_shutdown());
  EXPECT_EQ_UINT64(0, node->buffered_rows);
  EXPECT_EQ_UINT64(6, captured_requests_num);
  cdtime_mock = before;
  reset_config_test_state();
  return 0;
}

DEF_TEST(worker_lifecycle) {
  reset_config_test_state();
  CHECK_ZERO(config_single_node("node"));
  iotdb_node_t *node = iotdb_configured_nodes[0];

  CHECK_ZERO(iotdb_init());
  OK1(node->flush_thread_started, "flush worker thread started");
  CHECK_ZERO(iotdb_shutdown());
  OK1(!node->flush_thread_started, "flush worker thread stopped");

  reset_config_test_state();
  return 0;
}

DEF_TEST(shutdown_partial_failure) {
  reset_config_test_state();
  CHECK_ZERO(config_single_node("first"));
  CHECK_ZERO(config_single_node("second"));
  for (size_t i = 0; i < 2; i++) {
    iotdb_configured_nodes[i]->post = fake_post;
    iotdb_configured_nodes[i]->create_tables = false;
  }
  CHECK_ZERO(write_gauge(0, "failed"));
  CHECK_ZERO(write_gauge(0, "failed"));
  CHECK_ZERO(write_gauge(1, "healthy"));
  iotdb_node_t *first = iotdb_configured_nodes[0];
  iotdb_node_t *second = iotdb_configured_nodes[1];

  /* collectd stops readers and writers, then flushes before shutdown. */
  fake_post_status = EIO;
  for (size_t i = 0; i < 2; i++) {
    CHECK_ZERO(fake_plugin_unregister_read(fake_read_callbacks[i].name));
    CHECK_ZERO(fake_plugin_unregister_write(fake_write_callbacks[i].name));
    EXPECT_EQ_INT(EIO,
                  fake_flush_cb(0, NULL, &fake_flush_callbacks[i].user_data));
  }
  fake_post_status = 0;
  sstrncpy(fake_fail_table, first->tables[0].name, sizeof(fake_fail_table));
  EXPECT_EQ_INT(EIO, iotdb_shutdown());
  EXPECT_EQ_UINT64(0, iotdb_configured_nodes_num);
  EXPECT_EQ_UINT64(2, first->buffered_rows);
  EXPECT_EQ_UINT64(0, second->buffered_rows);
  EXPECT_EQ_UINT64(4, captured_requests_num);

  /* Destruction must not issue another request after reporting the loss. */
  reset_fake_registrations();
  EXPECT_EQ_UINT64(4, captured_requests_num);
  reset_requests();
  return 0;
}

DEF_TEST(flush_only_current_table) {
  reset_config_test_state();

  iotdb_node_t *node =
      make_node(/* create_tables = */ false, /* batch_size = */ 1);
  CHECK_NOT_NULL(node);

  strbuf_t table_a = STRBUF_CREATE;
  strbuf_t table_b = STRBUF_CREATE;
  CHECK_ZERO(iotdb_format_table_name(&table_a, "collectd_", "unit.a"));
  CHECK_ZERO(iotdb_format_table_name(&table_b, "collectd_", "unit.b"));

  metric_t metric_a = {
      .value = {.gauge = 1.5},
      .time = TIME_T_TO_CDTIME_T(100),
  };
  metric_family_t family_a = {
      .name = "unit.a",
      .type = METRIC_TYPE_GAUGE,
      .metric =
          {
              .ptr = &metric_a,
              .num = 1,
          },
  };
  metric_a.family = &family_a;

  metric_t metric_b = {
      .value = {.gauge = 10.5},
      .time = TIME_T_TO_CDTIME_T(102),
  };
  metric_family_t family_b = {
      .name = "unit.b",
      .type = METRIC_TYPE_GAUGE,
      .metric =
          {
              .ptr = &metric_b,
              .num = 1,
          },
  };
  metric_b.family = &family_b;

  user_data_t user_data = {
      .data = node,
  };

  sstrncpy(fake_fail_table, table_a.ptr, sizeof(fake_fail_table));
  EXPECT_EQ_INT(EIO, iotdb_write(&family_a, &user_data));
  EXPECT_EQ_UINT64(1, captured_requests_num);
  EXPECT_EQ_UINT64(1, node->buffered_rows);

  sstrncpy(fake_fail_table, table_b.ptr, sizeof(fake_fail_table));
  EXPECT_EQ_INT(EIO, iotdb_write(&family_b, &user_data));
  EXPECT_EQ_UINT64(2, captured_requests_num);
  EXPECT_EQ_UINT64(2, node->buffered_rows);

  /* Table A succeeds while table B still has a failed batch. The write for
   * table A must not be blocked by table B's retry. */
  metric_a.value.gauge = 2.5;
  metric_a.time = TIME_T_TO_CDTIME_T(101);
  CHECK_ZERO(iotdb_write(&family_a, &user_data));

  EXPECT_EQ_UINT64(4, captured_requests_num);
  EXPECT_EQ_UINT64(1, node->buffered_rows);
  iotdb_table_t *table = iotdb_find_table(node, table_a.ptr);
  CHECK_NOT_NULL(table);
  EXPECT_EQ_UINT64(0, table->rows_num);
  table = iotdb_find_table(node, table_b.ptr);
  CHECK_NOT_NULL(table);
  EXPECT_EQ_UINT64(1, table->rows_num);
  CHECK_NOT_NULL(captured_requests[3].body);
  OK1(strstr(captured_requests[3].body, table_a.ptr) != NULL,
      "last request targets table A");
  OK1(strstr(captured_requests[3].body, "2.5") != NULL,
      "current metric was retained");

  fake_fail_table[0] = '\0';
  CHECK_ZERO(iotdb_flush(0, NULL, &user_data));
  EXPECT_EQ_UINT64(0, node->buffered_rows);

  iotdb_node_free(node);
  reset_config_test_state();
  STRBUF_DESTROY(table_a);
  STRBUF_DESTROY(table_b);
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
  reset_config_test_state();

  RUN_TEST(format_table_name);
  RUN_TEST(json_string);
  RUN_TEST(format_labels);
  RUN_TEST(time_precision);
  RUN_TEST(field_type);
  RUN_TEST(response_code);
  RUN_TEST(write_and_flush);
  RUN_TEST(retry_failed_table_creation);
  RUN_TEST(batch_flush_and_counter_clip);
  RUN_TEST(retry_failed_batch);
  RUN_TEST(flush_failure_retries_on_next_timer);
  RUN_TEST(insecure_http);
  RUN_TEST(config_url);
  RUN_TEST(config_timeout);
  RUN_TEST(periodic_flush);
  RUN_TEST(worker_lifecycle);
  RUN_TEST(shutdown_partial_failure);
  RUN_TEST(config_duplicate_node_name);
  RUN_TEST(config_registration_failure);
  RUN_TEST(config_rollback_on_node_error);
  RUN_TEST(flush_only_current_table);
  RUN_TEST(skip_non_finite_values);

  END_TEST;
}
