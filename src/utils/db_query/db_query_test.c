/*
 * Copyright (C) 2026 Takuro Ashie <ashie@clear-code.com>
 * SPDX-License-Identifier: MIT
 */

#include "collectd.h"
#include "plugin.h"
#include "testing.h"
#include "utils/common/common.h"

static size_t submissions;
static metric_family_t *captured;
static value_list_t legacy;
static value_t legacy_value;

static int capture_metric(metric_family_t const *fam) {
  metric_family_free(captured);
  captured = metric_family_clone_shallow(fam);
  submissions++;
  return captured ? metric_family_append_list(captured, fam->metric) : ENOMEM;
}

static void reset_capture(void) {
  metric_family_free(captured);
  captured = NULL;
  submissions = 0;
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

#define PAIR_OPTION(k, a, b)                                                   \
  {                                                                            \
    .key = k, .values_num = 2, .values = (oconfig_value_t[]) {                 \
      {.type = OCONFIG_TYPE_STRING, .value.string = a},                        \
          {.type = OCONFIG_TYPE_STRING, .value.string = b},                    \
    }                                                                          \
  }

static int create_query(bool metric, udb_query_t ***queries, size_t *num,
                        oconfig_item_t *options, int count) {
  oconfig_item_t query = OPTION("Query", "sample");
  query.children = (oconfig_item_t[]){
      OPTION("Statement", "SELECT * FROM sample"),
      {.key = "Result", .children = options, .children_num = count}};
  query.children_num = 2;
  if (metric)
    return udb_query_create_metric(queries, num, &query, NULL);
  return udb_query_create(queries, num, &query, NULL);
}

DEF_TEST(metric_result) {
  oconfig_item_t options[] = {OPTION("MetricFamilyName", "test.bytes"),
                              OPTION("Unit", "By"),
                              OPTION("Type", "counter"),
                              OPTION("MetadataFrom", "owner"),
                              OPTION("Help", "Bytes read."),
                              PAIR_OPTION("Label", "test.operation", "read"),
                              PAIR_OPTION("Label", "test.source", "disk")};
  udb_query_t **queries = NULL;
  size_t num = 0;
  EXPECT_EQ_INT(0, create_query(true, &queries, &num, options,
                                STATIC_ARRAY_SIZE(options)));
  EXPECT_EQ_INT(1, num);
  udb_query_t *q = queries[0];
  udb_query_preparation_area_t *area = udb_query_allocate_preparation_area(q);
  CHECK_NOT_NULL(area);
  char *columns[] = {"bytes", "owner", "device", "test.kind"};
  EXPECT_EQ_INT(0, udb_query_prepare_result(q, area, "server", "postgresql",
                                            "metrics", columns,
                                            STATIC_ARRAY_SIZE(columns)));
  CHECK_ZERO(
      udb_query_set_metric_label(q, area, "db.system.name", "postgresql"));
  CHECK_ZERO(udb_query_set_metric_label(q, area, "db.namespace", "metrics"));
  char *row[] = {"18446744073709551615", "alice", "disk-1", "data"};
  CHECK_ZERO(udb_query_handle_result(q, area, row));
  EXPECT_EQ_INT(1, submissions);
  CHECK_NOT_NULL(captured);
  EXPECT_EQ_STR("test.bytes", captured->name);
  EXPECT_EQ_STR("By", captured->unit);
  EXPECT_EQ_STR("Bytes read.", captured->help);
  EXPECT_EQ_INT(METRIC_TYPE_COUNTER, captured->type);
  EXPECT_EQ_INT(1, captured->metric.num);
  metric_t const *m = captured->metric.ptr;
  EXPECT_EQ_UINT64(UINT64_MAX, m->value.counter);
  EXPECT_EQ_STR("server", metric_label_get(m, "server.address"));
  EXPECT_EQ_STR("postgresql", metric_label_get(m, "db.system.name"));
  EXPECT_EQ_STR("metrics", metric_label_get(m, "db.namespace"));
  EXPECT_EQ_STR("data", metric_label_get(m, "test.kind"));
  EXPECT_EQ_STR("disk-1", metric_label_get(m, "postgresql.result.device"));
  EXPECT_EQ_STR("read", metric_label_get(m, "test.operation"));
  EXPECT_EQ_STR("disk", metric_label_get(m, "test.source"));
  EXPECT_EQ_INT(7, m->label.num);
  char *owner = NULL;
  EXPECT_EQ_INT(0, meta_data_get_string(m->meta, "owner", &owner));
  EXPECT_EQ_STR("alice", owner);
  sfree(owner);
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
  /* The mock daemon provides a single derive data source named MAGIC. */
  oconfig_item_t options[] = {
      OPTION("Type", "MAGIC"), OPTION("InstancePrefix", "read"),
      OPTION("InstancesFrom", "device"), OPTION("ValuesFrom", "bytes")};
  udb_query_t **queries = NULL;
  size_t num = 0;
  EXPECT_EQ_INT(0, create_query(false, &queries, &num, options,
                                STATIC_ARRAY_SIZE(options)));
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

static int create_scan_query(udb_query_t **q,
                             udb_query_preparation_area_t **area) {
  oconfig_item_t first[] = {OPTION("MetricFamilyName", "test.scans"),
                            OPTION("Type", "counter"),
                            OPTION("ValueFrom", "scans"),
                            PAIR_OPTION("Label", "test.source", "index")};
  oconfig_item_t second[] = {OPTION("MetricFamilyName", "test.rows"),
                             OPTION("Type", "counter"),
                             OPTION("ValueFrom", "rows"),
                             OPTION("MetadataFrom", "owner"),
                             OPTION("LabelFrom", "device"),
                             PAIR_OPTION("LabelFrom", "kind", "test.kind"),
                             PAIR_OPTION("Label", "test.source", "table")};
  oconfig_item_t query = OPTION("Query", "sample");
  query.children =
      (oconfig_item_t[]){OPTION("Statement", "SELECT * FROM sample"),
                         {.key = "Result",
                          .children = first,
                          .children_num = STATIC_ARRAY_SIZE(first)},
                         {.key = "Result",
                          .children = second,
                          .children_num = STATIC_ARRAY_SIZE(second)}};
  query.children_num = 3;

  udb_query_t **queries = NULL;
  size_t num = 0;
  CHECK_ZERO(udb_query_create_metric(&queries, &num, &query, NULL));
  EXPECT_EQ_INT(1, num);
  *q = queries[0];
  sfree(queries);
  *area = udb_query_allocate_preparation_area(*q);
  CHECK_NOT_NULL(*area);
  return 0;
}

static int prepare_scan_query(udb_query_t *q,
                              udb_query_preparation_area_t *area, char *device,
                              char *extra) {
  char *names[] = {device, "kind", extra, "owner", "scans", "rows"};
  return udb_query_prepare_result(q, area, "server", "postgresql", "db", names,
                                  STATIC_ARRAY_SIZE(names));
}

DEF_TEST(metric_columns) {
  udb_query_t *q;
  udb_query_preparation_area_t *area;
  CHECK_ZERO(create_scan_query(&q, &area));
  CHECK_ZERO(prepare_scan_query(q, area, "device", "extra"));
  udb_result_preparation_area_t *a = area->result_prep_areas;
  udb_result_preparation_area_t *b = a->next;
  EXPECT_EQ_INT(4, a->value_pos);
  EXPECT_EQ_INT(5, b->value_pos);
  EXPECT_EQ_STR("postgresql.result.extra", a->label_names[2]);
  EXPECT_EQ_STR("postgresql.result.device", b->label_names[0]);
  EXPECT_EQ_STR("test.kind", b->label_names[1]);
  OK(b->label_names[2] == NULL);
  for (size_t i = 3; i < area->column_num; i++) {
    OK(a->label_names[i] == NULL);
    OK(b->label_names[i] == NULL);
  }

  udb_query_finish_result(q, area);
  EXPECT_EQ_INT(-ENOENT, prepare_scan_query(q, area, "missing", "extra"));
  udb_query_delete_preparation_area(area);
  udb_query_free_one(q);
  return 0;
}

DEF_TEST(static_label_from_conflict) {
  oconfig_item_t options[] = {
      OPTION("MetricFamilyName", "test.bytes"), OPTION("Type", "counter"),
      PAIR_OPTION("Label", "test.direction", "rx"),
      PAIR_OPTION("LabelFrom", "direction", "test.direction")};
  udb_query_t **queries = NULL;
  size_t num = 0;
  CHECK_ZERO(
      create_query(true, &queries, &num, options, STATIC_ARRAY_SIZE(options)));
  udb_query_preparation_area_t *area =
      udb_query_allocate_preparation_area(queries[0]);
  CHECK_NOT_NULL(area);
  char *columns[] = {"bytes", "direction"};
  EXPECT_EQ_INT(-EEXIST, udb_query_prepare_result(queries[0], area, "server",
                                                  "postgresql", "db", columns,
                                                  STATIC_ARRAY_SIZE(columns)));
  udb_query_delete_preparation_area(area);
  udb_query_free(queries, num);
  return 0;
}

DEF_TEST(metric_label_conflicts) {
  udb_query_t *q;
  udb_query_preparation_area_t *area;
  CHECK_ZERO(create_scan_query(&q, &area));

  /* Only the second result explicitly maps a column to test.kind. */
  CHECK_ZERO(prepare_scan_query(q, area, "device", "extra"));
  EXPECT_EQ_INT(EEXIST,
                udb_query_set_metric_label(q, area, "test.kind", "data"));
  EXPECT_EQ_INT(EEXIST,
                udb_query_set_metric_label(q, area, "test.source", "db"));
  udb_query_finish_result(q, area);

  EXPECT_EQ_INT(-EEXIST, prepare_scan_query(q, area, "device", "test.source"));
  CHECK_ZERO(prepare_scan_query(q, area, "device", "db.namespace"));
  EXPECT_EQ_INT(EEXIST,
                udb_query_set_metric_label(q, area, "db.namespace", "db"));
  udb_query_finish_result(q, area);

  EXPECT_EQ_INT(-EEXIST,
                prepare_scan_query(q, area, "device", "server.address"));
  EXPECT_EQ_INT(-EEXIST, prepare_scan_query(q, area, "device",
                                            "postgresql.result.device"));
  EXPECT_EQ_INT(-EEXIST, prepare_scan_query(q, area, "device", "device"));
  udb_query_delete_preparation_area(area);
  udb_query_free_one(q);
  return 0;
}

static int check_rows_metric(void) {
  EXPECT_EQ_INT(1, submissions);
  CHECK_NOT_NULL(captured);
  EXPECT_EQ_STR("test.rows", captured->name);
  EXPECT_EQ_INT(1, captured->metric.num);
  EXPECT_EQ_UINT64(42, captured->metric.ptr[0].value.counter);
  EXPECT_EQ_STR("table", metric_label_get(captured->metric.ptr, "test.source"));
  EXPECT_EQ_STR("data", metric_label_get(captured->metric.ptr, "test.kind"));
  return 0;
}

DEF_TEST(multiple_results) {
  udb_query_t *q;
  udb_query_preparation_area_t *area;
  CHECK_ZERO(create_scan_query(&q, &area));
  CHECK_ZERO(prepare_scan_query(q, area, "device", "extra"));

  char *row[] = {"disk", "data", "extra", "alice", NULL, NULL};
  CHECK_ZERO(udb_query_handle_result(q, area, row));
  EXPECT_EQ_INT(0, submissions);

  row[4] = "17";
  CHECK_ZERO(udb_query_handle_result(q, area, row));
  EXPECT_EQ_INT(1, submissions);
  CHECK_NOT_NULL(captured);
  EXPECT_EQ_UINT64(17, captured->metric.ptr->value.counter);
  EXPECT_EQ_STR("index", metric_label_get(captured->metric.ptr, "test.source"));
  EXPECT_EQ_STR("disk", metric_label_get(captured->metric.ptr,
                                         "postgresql.result.device"));
  reset_capture();

  row[4] = "invalid";
  OK(udb_query_handle_result(q, area, row) != 0);
  EXPECT_EQ_INT(0, submissions);

  row[5] = "42";
  OK(udb_query_handle_result(q, area, row) != 0);
  CHECK_ZERO(check_rows_metric());
  reset_capture();

  row[4] = NULL;
  CHECK_ZERO(udb_query_handle_result(q, area, row));
  CHECK_ZERO(check_rows_metric());

  udb_query_finish_result(q, area);
  udb_query_delete_preparation_area(area);
  udb_query_free_one(q);
  return 0;
}

DEF_TEST(invalid_result) {
  udb_query_t **queries = NULL;
  size_t num = 0;
  oconfig_item_t missing_name[] = {OPTION("Type", "counter")};
  oconfig_item_t missing_type[] = {OPTION("MetricFamilyName", "test.bytes")};
  OK(create_query(true, &queries, &num, missing_name, 1) != 0);
  OK(create_query(true, &queries, &num, missing_type, 1) != 0);

  oconfig_item_t options[] = {
      OPTION("Type", "counter"), OPTION("MetricFamilyName", "test.bytes"),
      OPTION("ValueFrom", "bytes"), OPTION("ValueFrom", "another")};
  OK(create_query(true, &queries, &num, options, STATIC_ARRAY_SIZE(options)) !=
     0);

  oconfig_item_t labels[] = {OPTION("Type", "counter"),
                             OPTION("MetricFamilyName", "test.bytes"),
                             PAIR_OPTION("Label", "direction", "rx"),
                             PAIR_OPTION("Label", "direction", "tx")};
  OK(create_query(true, &queries, &num, labels, STATIC_ARRAY_SIZE(labels)) !=
     0);
  labels[2].values[1].value.string = "";
  OK(create_query(true, &queries, &num, labels, 3) != 0);
  labels[2].values[1] =
      (oconfig_value_t){.type = OCONFIG_TYPE_NUMBER, .value.number = 1};
  OK(create_query(true, &queries, &num, labels, 3) != 0);
  labels[2].values_num = 1;
  OK(create_query(true, &queries, &num, labels, 3) != 0);

  /* Legacy options are invalid in a metric result and vice versa. */
  options[2].key = "ValuesFrom";
  OK(create_query(true, &queries, &num, options, 3) != 0);
  OK(create_query(false, &queries, &num, options, 3) != 0);
  options[2].key = "InstancePrefix";
  OK(create_query(true, &queries, &num, options, 3) != 0);
  oconfig_item_t bad_type[] = {OPTION("Type", "invalid"),
                               OPTION("MetricFamilyName", "test.bytes")};
  OK(create_query(true, &queries, &num, bad_type,
                  STATIC_ARRAY_SIZE(bad_type)) != 0);
  EXPECT_EQ_INT(0, num);
  OK(queries == NULL);
  return 0;
}

int main(void) {
  RUN_TEST(metric_result);
  reset_capture();
  RUN_TEST(metric_columns);
  RUN_TEST(metric_label_conflicts);
  RUN_TEST(static_label_from_conflict);
  RUN_TEST(multiple_results);
  reset_capture();
  RUN_TEST(metric_value);
  RUN_TEST(legacy_result);
  RUN_TEST(invalid_result);
  END_TEST;
}
