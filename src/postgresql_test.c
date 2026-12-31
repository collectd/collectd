/*
 * Copyright (C) 2026 Takuro Ashie <ashie@clear-code.com>
 * SPDX-License-Identifier: MIT
 */

#include "collectd.h"
#include "testing.h"
#include "utils/common/common.h"
#include "utils_time.h"
#include <libpq-fe.h>

/* Record bound parameters instead of opening a connection. */
struct pg_conn {
  size_t calls;
  size_t commits;
  cdtime_t write_time;
  bool fail_commit;
  struct {
    char *statement;
    char *params[7];
  } rows[4];
};

static PGresult *capture_statement(PGconn *conn, const char *statement,
                                   int count, const char *const *params) {
  if (conn->calls >= STATIC_ARRAY_SIZE(conn->rows) ||
      count != STATIC_ARRAY_SIZE(conn->rows[0].params))
    return PQmakeEmptyPGresult(NULL, PGRES_FATAL_ERROR);

  cdtime_mock += conn->write_time;
  size_t i = conn->calls++;
  conn->rows[i].statement = strdup(statement);
  for (int j = 0; j < count; j++)
    if (params[j] != NULL)
      conn->rows[i].params[j] = strdup(params[j]);
  return PQmakeEmptyPGresult(NULL, PGRES_COMMAND_OK);
}

static void clear_rows(PGconn *conn) {
  for (size_t i = 0; i < conn->calls; i++) {
    sfree(conn->rows[i].statement);
    for (size_t j = 0; j < STATIC_ARRAY_SIZE(conn->rows[i].params); j++)
      sfree(conn->rows[i].params[j]);
  }
  conn->calls = 0;
}

static PGresult *capture_transaction(PGconn *conn, const char *sql) {
  if (strcmp(sql, "COMMIT") == 0) {
    conn->commits++;
    if (conn->fail_commit)
      return PQmakeEmptyPGresult(NULL, PGRES_FATAL_ERROR);
  }
  return PQmakeEmptyPGresult(NULL, PGRES_COMMAND_OK);
}

#define PQexec(conn, sql) capture_transaction(conn, sql)
#define PQstatus(conn) CONNECTION_OK
#define PQserverVersion(conn) 160000
#define PQerrorMessage(conn) "unexpected SQL parameters"
#define PQexecParams(conn, sql, n, types, params, lengths, formats, result)    \
  capture_statement(conn, sql, n, params)
#include "postgresql.c"

DEF_TEST(write_family) {
  PGconn conn = {0};
  c_psql_writer_t writer = {.statement = "raw"};
  c_psql_database_t db = {.conn = &conn,
                          .writers = &writer,
                          .writers_num = 1,
                          .db_lock = PTHREAD_MUTEX_INITIALIZER};
  user_data_t ud = {.data = &db};
  metric_family_t fam = {
      .name = "test.size",
      .type = METRIC_TYPE_UP_DOWN,
      .unit = "By",
      .resource = {.ptr = (label_pair_t[]){{"host.name", "db"}}, .num = 1}};
  CHECK_ZERO(c_psql_write(&fam, &ud));
  EXPECT_EQ_INT(0, conn.calls);

  CHECK_ZERO(metric_family_append(&fam, "table", "a\"b",
                                  (value_t){.up_down = -5}, NULL));
  CHECK_ZERO(metric_family_append(&fam, "table", "orders",
                                  (value_t){.up_down = 42}, NULL));
  CHECK_ZERO(c_psql_write(&fam, &ud));
  EXPECT_EQ_INT(2, conn.calls);
  char **params = conn.rows[0].params;
  CHECK_NOT_NULL(params[0]);
  EXPECT_EQ_STR("test.size", params[1]);
  EXPECT_EQ_STR("up_down", params[2]);
  EXPECT_EQ_STR("By", params[3]);
  EXPECT_EQ_STR("{\"host.name\":\"db\"}", params[4]);
  EXPECT_EQ_STR("{\"table\":\"a\\\"b\"}", params[5]);
  EXPECT_EQ_STR("-5", params[6]);
  EXPECT_EQ_STR("{\"table\":\"orders\"}", conn.rows[1].params[5]);
  EXPECT_EQ_STR("42", conn.rows[1].params[6]);

  clear_rows(&conn);
  metric_family_metric_reset(&fam);
  pthread_mutex_destroy(&db.db_lock);
  return 0;
}

DEF_TEST(commit_interval) {
  PGconn conn = {.write_time = TIME_T_TO_CDTIME_T(1)};
  c_psql_writer_t writer = {.statement = "raw"};
  c_psql_database_t db = {.conn = &conn,
                          .writers = &writer,
                          .writers_num = 1,
                          .commit_interval = TIME_T_TO_CDTIME_T(1),
                          .db_lock = PTHREAD_MUTEX_INITIALIZER};
  user_data_t ud = {.data = &db};
  metric_family_t fam = {.name = "test.size", .type = METRIC_TYPE_GAUGE};
  CHECK_ZERO(
      metric_family_append(&fam, "table", "a", (value_t){.gauge = 1}, NULL));
  CHECK_ZERO(
      metric_family_append(&fam, "table", "b", (value_t){.gauge = 2}, NULL));
  CHECK_ZERO(c_psql_write(&fam, &ud));
  EXPECT_EQ_INT(2, conn.commits);

  conn.fail_commit = true;
  OK(c_psql_write(&fam, &ud) != 0);
  EXPECT_EQ_UINT64(0, db.next_commit);
  CHECK_ZERO(c_psql_begin(&db));
  OK(c_psql_flush(0, NULL, &ud) != 0);
  clear_rows(&conn);
  metric_family_metric_reset(&fam);
  pthread_mutex_destroy(&db.db_lock);
  return 0;
}

DEF_TEST(store_rates) {
  PGconn conn = {0};
  c_psql_writer_t outputs[] = {{.statement = "rates", .store_rates = true},
                               {.statement = "raw", .store_rates = false}};
  c_psql_database_t db = {.conn = &conn,
                          .writers = outputs,
                          .writers_num = STATIC_ARRAY_SIZE(outputs),
                          .db_lock = PTHREAD_MUTEX_INITIALIZER};
  user_data_t ud = {.data = &db};
  metric_family_t fam = {.name = "test.counter", .type = METRIC_TYPE_COUNTER};
  metric_t m = {.family = &fam,
                .time = TIME_T_TO_CDTIME_T(100),
                .value.counter = UINT64_MAX - 5};
  fam.metric = (metric_list_t){.ptr = &m, .num = 1};

  /* Only the raw writer can use the first sample. */
  CHECK_ZERO(uc_update(&fam));
  CHECK_ZERO(c_psql_write(&fam, &ud));
  EXPECT_EQ_INT(1, conn.calls);
  EXPECT_EQ_STR("raw", conn.rows[0].statement);
  EXPECT_EQ_STR("counter", conn.rows[0].params[2]);
  EXPECT_EQ_STR(NULL, conn.rows[0].params[3]);
  EXPECT_EQ_STR("{}", conn.rows[0].params[4]);
  EXPECT_EQ_STR("{}", conn.rows[0].params[5]);

  fam.unit = "By";
  m.time += TIME_T_TO_CDTIME_T(2);
  m.value.counter += 5;
  CHECK_ZERO(uc_update(&fam));
  CHECK_ZERO(c_psql_write(&fam, &ud));
  EXPECT_EQ_INT(3, conn.calls);
  EXPECT_EQ_STR("rates", conn.rows[1].statement);
  EXPECT_EQ_STR("gauge", conn.rows[1].params[2]);
  EXPECT_EQ_STR("By/s", conn.rows[1].params[3]);
  EXPECT_EQ_STR("By", conn.rows[2].params[3]);
  EXPECT_EQ_STR("2.5", conn.rows[1].params[6]);
  EXPECT_EQ_STR("raw", conn.rows[2].statement);
  EXPECT_EQ_STR("counter", conn.rows[2].params[2]);
  EXPECT_EQ_STR("18446744073709551615", conn.rows[2].params[6]);

  clear_rows(&conn);
  pthread_mutex_destroy(&db.db_lock);
  return 0;
}

DEF_TEST(invalid_result_after_param) {
  oconfig_value_t name = {.type = OCONFIG_TYPE_STRING,
                          .value.string = "sample"};
  oconfig_value_t sql = {.type = OCONFIG_TYPE_STRING,
                         .value.string = "SELECT $1"};
  oconfig_value_t param = {.type = OCONFIG_TYPE_STRING,
                           .value.string = "database"};
  oconfig_item_t children[] = {
      {.key = "Statement", .values_num = 1, .values = &sql},
      {.key = "Param", .values_num = 1, .values = &param},
      {.key = "Result"},
  };
  oconfig_item_t query = {.key = "Query",
                          .values_num = 1,
                          .values = &name,
                          .children_num = STATIC_ARRAY_SIZE(children),
                          .children = children};
  udb_query_t **list = NULL;
  size_t num = 0;
  /* The empty Result must trigger cleanup of the parsed parameter. */
  OK(udb_query_create_metric(&list, &num, &query, config_query_callback) != 0);
  EXPECT_EQ_INT(0, num);
  OK(list == NULL);
  return 0;
}

int main(void) {
  RUN_TEST(invalid_result_after_param);
  RUN_TEST(write_family);
  RUN_TEST(commit_interval);
  RUN_TEST(store_rates);
  END_TEST;
}
