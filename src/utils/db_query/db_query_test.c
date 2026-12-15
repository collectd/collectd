/*
 * Copyright (C) 2026 Takuro Ashie <ashie@clear-code.com>
 * SPDX-License-Identifier: MIT
 */

#include "plugin.h"
#include "testing.h"
#include "utils/common/common.h"
#include "collectd.h"

static size_t submissions;
static value_list_t legacy;
static value_t legacy_value;

static int capture_metric(metric_family_t const *fam) {
  submissions++;
  EXPECT_EQ_STR("test.bytes", fam->name);
  EXPECT_EQ_STR("By", fam->unit);
  EXPECT_EQ_STR("Bytes read.", fam->help);
  EXPECT_EQ_INT(METRIC_TYPE_COUNTER, fam->type);
  EXPECT_EQ_INT(1, fam->metric.num);
  metric_t const *m = fam->metric.ptr;
  EXPECT_EQ_UINT64(UINT64_MAX, m->value.counter);
  EXPECT_EQ_STR("server", metric_label_get(m, "server.address"));
  if (metric_label_get(m, "db.system.name") != NULL) {
    EXPECT_EQ_STR("postgresql", metric_label_get(m, "db.system.name"));
    EXPECT_EQ_STR("metrics", metric_label_get(m, "db.namespace"));
    EXPECT_EQ_STR(NULL, metric_label_get(m, "collectd.plugin.instance"));
  } else {
    EXPECT_EQ_STR("dbi", metric_label_get(m, "collectd.plugin.name"));
    EXPECT_EQ_STR("other", metric_label_get(m, "collectd.plugin.instance"));
  }
  EXPECT_EQ_STR("read", metric_label_get(m, "collectd.type.instance"));
  EXPECT_EQ_STR("data", metric_label_get(m, "test.kind"));
  EXPECT_EQ_STR("disk-1", metric_label_get(m, "device"));
  OK(metric_label_get(m, "owner") == NULL);
  char *owner = NULL;
  EXPECT_EQ_INT(0, meta_data_get_string(m->meta, "owner", &owner));
  EXPECT_EQ_STR("alice", owner);
  sfree(owner);
  return 0;
}

static int capture_values(value_list_t const *vl) {
  legacy = *vl;
  legacy_value = vl->values[0];
  legacy.values = &legacy_value;
  return 0;
}

#define plugin_dispatch_metric_family capture_metric
#define plugin_dispatch_values capture_values
#include "db_query.c"

#define OPTION(k, v)                                                           \
  {                                                                            \
    .key = k, .values_num = 1, .values = (oconfig_value_t[]) {                 \
      { .type = OCONFIG_TYPE_STRING, .value.string = v }                       \
    }                                                                          \
  }

static int create_query(udb_query_t ***queries, size_t *num,
                        oconfig_item_t *options, int count) {
  oconfig_item_t query = OPTION("Query", "sample");
  query.children = (oconfig_item_t[]){
      OPTION("Statement", "SELECT * FROM sample"),
      {.key = "Result", .children = options, .children_num = count}};
  query.children_num = 2;
  return udb_query_create(queries, num, &query, NULL);
}

DEF_TEST(metric_result) {
  submissions = 0;
  oconfig_item_t options[] = {
      OPTION("Metric", "test.bytes"),
      OPTION("Unit", "By"),
      OPTION("Type", "counter"),
      OPTION("InstancePrefix", "read"),
      OPTION("InstancesFrom", "device"),
      OPTION("MetadataFrom", "owner"),
      OPTION("ValuesFrom", "bytes"),
      OPTION("Help", "Bytes read."),
      {.key = "Label",
       .values_num = 2,
       .values = (oconfig_value_t[]){
           {.type = OCONFIG_TYPE_STRING, .value.string = "test.kind"},
           {.type = OCONFIG_TYPE_STRING, .value.string = "data"}}}};
  udb_query_t **queries = NULL;
  size_t num = 0;
  EXPECT_EQ_INT(
      0, create_query(&queries, &num, options, STATIC_ARRAY_SIZE(options)));
  EXPECT_EQ_INT(1, num);
  udb_query_t *q = queries[0];
  udb_query_preparation_area_t *area = udb_query_allocate_preparation_area(q);
  CHECK_NOT_NULL(area);
  char *columns[] = {"owner", "bytes", "device"};
  EXPECT_EQ_INT(0, udb_query_prepare_result(q, area, "server", "postgresql",
                                            "metrics", columns,
                                            STATIC_ARRAY_SIZE(columns)));
  CHECK_ZERO(udb_query_set_metric_label(area, "db.system.name", "postgresql"));
  CHECK_ZERO(udb_query_set_metric_label(area, "db.namespace", "metrics"));
  char *row[] = {"alice", "invalid", "disk-1"};
  OK(udb_query_handle_result(q, area, row) != 0);
  EXPECT_EQ_INT(0, submissions);
  row[1] = "18446744073709551615";
  EXPECT_EQ_INT(0, udb_query_handle_result(q, area, row));
  EXPECT_EQ_INT(1, submissions);
  udb_query_finish_result(q, area);

  CHECK_ZERO(udb_query_prepare_result(q, area, "server", "dbi", "other",
                                      columns, STATIC_ARRAY_SIZE(columns)));
  CHECK_ZERO(udb_query_handle_result(q, area, row));
  EXPECT_EQ_INT(2, submissions);
  udb_query_finish_result(q, area);
  udb_query_delete_preparation_area(area);
  udb_query_free(queries, num);
  return 0;
}

DEF_TEST(metric_value) {
  value_t value;
  CHECK_ZERO(udb_parse_metric_value(" 08 ", METRIC_TYPE_COUNTER, &value));
  EXPECT_EQ_UINT64(8, value.counter);
  OK(udb_parse_metric_value(" -1", METRIC_TYPE_COUNTER, &value) != 0);
  OK(udb_parse_metric_value("18446744073709551616", METRIC_TYPE_COUNTER,
                            &value) != 0);
  CHECK_ZERO(udb_parse_metric_value("9223372036854775807", METRIC_TYPE_UP_DOWN,
                                    &value));
  OK(value.up_down == INT64_MAX);
  CHECK_ZERO(udb_parse_metric_value("-9223372036854775808", METRIC_TYPE_UP_DOWN,
                                    &value));
  OK(value.up_down == INT64_MIN);
  OK(udb_parse_metric_value("9223372036854775808", METRIC_TYPE_UP_DOWN,
                            &value) != 0);
  OK(udb_parse_metric_value("-9223372036854775809", METRIC_TYPE_UP_DOWN,
                            &value) != 0);
  OK(udb_parse_metric_value("1.5", METRIC_TYPE_UP_DOWN, &value) != 0);
  OK(udb_parse_metric_value("42 bytes", METRIC_TYPE_GAUGE, &value) != 0);
  OK(udb_parse_metric_value("1e999", METRIC_TYPE_GAUGE, &value) != 0);
  OK(udb_parse_metric_value("-1", METRIC_TYPE_COUNTER_FP, &value) != 0);
  return 0;
}

DEF_TEST(legacy_result) {
  submissions = 0;
  /* The mock daemon provides a single derive data source named MAGIC. */
  oconfig_item_t options[] = {
      OPTION("Type", "MAGIC"), OPTION("InstancePrefix", "read"),
      OPTION("InstancesFrom", "device"), OPTION("ValuesFrom", "bytes")};
  udb_query_t **queries = NULL;
  size_t num = 0;
  EXPECT_EQ_INT(
      0, create_query(&queries, &num, options, STATIC_ARRAY_SIZE(options)));
  udb_query_t *q = queries[0];
  udb_query_preparation_area_t *area = udb_query_allocate_preparation_area(q);
  CHECK_NOT_NULL(area);
  char *columns[] = {"device", "bytes"};
  char *row[] = {"disk-1", "-23"};
  EXPECT_EQ_INT(0,
                udb_query_prepare_result(q, area, "server", "dbi", "metrics",
                                         columns, STATIC_ARRAY_SIZE(columns)));
  EXPECT_EQ_INT(0, udb_query_handle_result(q, area, row));
  EXPECT_EQ_INT(0, submissions);
  EXPECT_EQ_STR("MAGIC", legacy.type);
  EXPECT_EQ_STR("dbi", legacy.plugin);
  EXPECT_EQ_STR("metrics", legacy.plugin_instance);
  EXPECT_EQ_STR("read-disk-1", legacy.type_instance);
  EXPECT_EQ_INT(1, legacy.values_len);
  EXPECT_EQ_INT(-23, legacy.values[0].derive);
  udb_query_finish_result(q, area);
  udb_query_delete_preparation_area(area);
  udb_query_free(queries, num);
  return 0;
}

DEF_TEST(invalid_result) {
  oconfig_item_t options[] = {
      OPTION("Type", "counter"), OPTION("ValuesFrom", "bytes"),
      OPTION("Unit", "By"), OPTION("Metric", "test.bytes"),
      OPTION("ValuesFrom", "another")};
  udb_query_t **queries = NULL;
  size_t num = 0;
  /* Unit without Metric, multiple values and an unsupported type. */
  OK(create_query(&queries, &num, options, 3) != 0);
  OK(create_query(&queries, &num, options, 5) != 0);
  options[0].values[0].value.string = "invalid";
  OK(create_query(&queries, &num, options, 4) != 0);
  options[2].key = "Help";
  options[0].values[0].value.string = "MAGIC";
  OK(create_query(&queries, &num, options, 3) != 0);
  options[2].key = "Label";
  OK(create_query(&queries, &num, options, 4) != 0);
  EXPECT_EQ_INT(0, num);
  OK(queries == NULL);
  return 0;
}

int main(void) {
  RUN_TEST(metric_result);
  RUN_TEST(metric_value);
  RUN_TEST(legacy_result);
  RUN_TEST(invalid_result);
  END_TEST;
}
