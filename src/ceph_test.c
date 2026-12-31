/**
 * collectd - src/ceph_test.c
 * Copyright (C) 2015      Florian octo Forster
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; only version 2 of the License is applicable.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin St, Fifth Floor, Boston, MA  02110-1301 USA
 *
 * Authors:
 *   Florian octo Forster <octo at collectd.org>
 **/

#include "collectd.h"

#include "plugin.h"

/* Record the values sent by the plugin. */
static int test_dispatch_values(value_list_t const *vl);
#define plugin_dispatch_values test_dispatch_values

#undef _DEFAULT_SOURCE /* defined again by ceph.c */
#include "ceph.c"      /* sic */
#include "testing.h"

struct case_s {
  const char *key;
  const char *value;
};
typedef struct case_s case_t;

struct test_s {
  case_t *cases;
  size_t cases_num;
};
typedef struct test_s test_t;

static int test_handler(void *user, char const *val, char const *key) {
  test_t *t = user;
  size_t i;

  char status[1024];
  bool ok;

  /* special case for latency metrics. */
  if (strcmp("filestore.example_latency", key) == 0)
    return RETRY_AVGCOUNT;

  snprintf(status, sizeof(status),
           "unexpected call: test_handler(\"%s\") = \"%s\"", key, val);
  ok = false;

  for (i = 0; i < t->cases_num; i++) {
    if (strcmp(key, t->cases[i].key) != 0)
      continue;

    if (strcmp(val, t->cases[i].value) != 0) {
      snprintf(status, sizeof(status),
               "test_handler(\"%s\") = \"%s\", want \"%s\"", key, val,
               t->cases[i].value);
      ok = false;
      break;
    }

    snprintf(status, sizeof(status), "test_handler(\"%s\") = \"%s\"", key, val);
    ok = true;
    break;
  }

  OK1(ok, status);
  return ok ? 0 : -1;
}

/* Pass the numbers in a JSON document to test_handler. */
static int test_traverse(char const *json, size_t json_len, test_t *t) {
  return traverse_json(json, (uint32_t)json_len, test_handler, t);
}

DEF_TEST(traverse_json) {
  char const *json =
      "{\n"
      "    \"WBThrottle\": {\n"
      "        \"bytes_dirtied\": {\n"
      "            \"type\": 2,\n"
      "            \"description\": \"Dirty data\",\n"
      "            \"nick\": \"\"\n"
      "        },\n"
      "        \"bytes_wb\": {\n"
      "            \"type\": 2,\n"
      "            \"description\": \"Written data\",\n"
      "            \"nick\": \"\"\n"
      "        },\n"
      "        \"ios_dirtied\": {\n"
      "            \"type\": 2,\n"
      "            \"description\": \"Dirty operations\",\n"
      "            \"nick\": \"\"\n"
      "        },\n"
      "        \"ios_wb\": {\n"
      "            \"type\": 2,\n"
      "            \"description\": \"Written operations\",\n"
      "            \"nick\": \"\"\n"
      "        },\n"
      "        \"inodes_dirtied\": {\n"
      "            \"type\": 2,\n"
      "            \"description\": \"Entries waiting for write\",\n"
      "            \"nick\": \"\"\n"
      "        },\n"
      "        \"inodes_wb\": {\n"
      "            \"type\": 10,\n"
      "            \"description\": \"Written entries\",\n"
      "            \"nick\": \"\"\n"
      "        }\n"
      "    },\n"
      "    \"filestore\": {\n"
      "        \"journal_wr_bytes\": {\n"
      "            \"avgcount\": 23,\n"
      "            \"sum\": 3117\n"
      "        },\n"
      "        \"example_latency\": {\n"
      "            \"avgcount\": 42,\n"
      "            \"sum\": 4711\n"
      "        }\n"
      "    }\n"
      "}\n";
  case_t cases[] = {
      {"WBThrottle.bytes_dirtied.type", "2"},
      {"WBThrottle.bytes_wb.type", "2"},
      {"WBThrottle.ios_dirtied.type", "2"},
      {"WBThrottle.ios_wb.type", "2"},
      {"WBThrottle.inodes_dirtied.type", "2"},
      {"WBThrottle.inodes_wb.type", "10"},
      {"filestore.journal_wr_bytes.sum", "3117"},
      {"filestore.example_latency.avgcount", "42"},
      {"filestore.example_latency.sum", "4711"},
  };
  test_t t = {cases, STATIC_ARRAY_SIZE(cases)};

  CHECK_ZERO(test_traverse(json, strlen(json), &t));
  return 0;
}

DEF_TEST(parse_keys) {
  struct {
    const char *str;
    const char *want;
  } cases[] = {
      {"WBThrottle.bytes_dirtied.description.bytes_wb.description.ios_dirtied."
       "description.ios_wb.type",
       "WBThrottle.bytesDirtied.description.bytesWb.description.iosDirt"},
      {"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa:"
       "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
       "Aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},
      {"foo:bar", "FooBar"},
      {"foo:bar+", "FooBarPlus"},
      {"foo:bar-", "FooBarMinus"},
      {"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa+",
       "AaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaPlus"},
      {"aa.bb.cc.dd.ee.ff", "Aa.bb.cc.dd.ee.ff"},
      {"aa.bb.cc.dd.ee.ff.type", "Aa.bb.cc.dd.ee.ff"},
      {"aa.type", "Aa.type"},
      {"WBThrottle.bytes_dirtied.type", "WBThrottle.bytesDirtied"},
  };
  size_t i;

  for (i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    char got[64];

    CHECK_ZERO(parse_keys(got, sizeof(got), cases[i].str));
    EXPECT_EQ_STR(cases[i].want, got);
  }

  return 0;
}

/* Integers which are out of range are limited to it. The text of floating point
 * numbers is not changed. */
DEF_TEST(traverse_json_long_number) {
  char digits[256];
  memset(digits, '1', sizeof(digits) - 1);
  digits[sizeof(digits) - 1] = '\0';
  char number[300];
  ssnprintf(number, sizeof(number), "0.%s", digits);

  char *json = ssnprintf_alloc("{\"a\":%s,\"b\":[-%s],\"c\":[1,{},{\"d\":%s}]}",
                               digits, digits, number);
  CHECK_NOT_NULL(json);

  case_t cases[] = {
      {".a", "18446744073709551615"},
      {".b", "-9223372036854775808"},
      {".c", "1"},
      {"c.d", number},
  };
  test_t t = {cases, STATIC_ARRAY_SIZE(cases)};
  int before = check_count__;
  CHECK_ZERO(test_traverse(json, strlen(json), &t));
  EXPECT_EQ_INT(before + 5, check_count__);

  free(json);
  return 0;
}

/* Numbers without a key are ignored. */
DEF_TEST(traverse_json_no_key) {
  test_t t = {NULL, 0};
  EXPECT_EQ_INT(0, test_traverse("42", 2, &t));
  EXPECT_EQ_INT(0, test_traverse("[42]", 4, &t));
  return 0;
}

DEF_TEST(last_avg_unknown_counter) {
  struct ceph_daemon *d = calloc(1, sizeof(*d));
  CHECK_NOT_NULL(d);

  get_last_avg(d, "A", 0, 10.0, 1);
  get_last_avg(d, "B", 1, 10.0, 1);
  /* "C" is not in the list, but its index is below last_idx. */
  get_last_avg(d, "C", 0, 30.0, 3);
  EXPECT_EQ_INT(3, d->last_idx);
  EXPECT_EQ_STR("C", d->last_poll_data[2]->ds_name);
  EXPECT_EQ_DOUBLE(5.0, get_last_avg(d, "C", 2, 40.0, 5));

  ceph_daemon_free(d);
  return 0;
}

static char test_output[2048];

static int test_dispatch_values(value_list_t const *vl) {
  size_t len = strlen(test_output);
  if (strcmp("ceph_rate", vl->type) == 0)
    snprintf(test_output + len, sizeof(test_output) - len,
             "%s/%s-%s=%" PRIi64 "\n", vl->plugin_instance, vl->type,
             vl->type_instance, vl->values[0].derive);
  else
    snprintf(test_output + len, sizeof(test_output) - len,
             "%s/%s-%s=" GAUGE_FORMAT "\n", vl->plugin_instance, vl->type,
             vl->type_instance, vl->values[0].gauge);
  return 0;
}

/* Process the reply to a request. */
static int test_reply(struct ceph_daemon *d, uint32_t request_type,
                      char const *json) {
  struct cconn io = {
      .d = d,
      .request_type = request_type,
      .json = (char *)json,
      .json_len = (uint32_t)strlen(json),
  };
  test_output[0] = '\0';
  return cconn_process_json(&io);
}

#define COUNTER(name, type)                                                    \
  "\"" name "\":{\"type\":" type ",\"description\":\"d \\\"" name "\\\"\","    \
  "\"nick\":\"\"}"

DEF_TEST(schema_and_data) {
  char const *schema = "{\"osd\":{" COUNTER("op", "10") "," COUNTER(
      "op_latency",
      "5") ","
           "" COUNTER("numpg", "2") "},\"filestore\":{"
                                    "" COUNTER("journal_wr_bytes",
                                               "5") "," COUNTER("queue:len+",
                                                                "2") "}}";

  struct {
    char const *data;
    int want_status;
    char const *want;
  } cases[] = {
      {"{\"osd\":{\"op\":7,\"op_latency\":{\"avgcount\":2,\"sum\":3.0,"
       "\"avgtime\":1.5},\"numpg\":42},\"filestore\":{\"journal_wr_bytes\":{"
       "\"avgcount\":3,\"sum\":4096},\"queue:len+\":1}}",
       0,
       "osd.0/ceph_rate-Osd.op=7\n"
       "osd.0/ceph_latency-Osd.opLatency=nan\n"
       "osd.0/ceph_bytes-Osd.numpg=42\n"
       "osd.0/ceph_rate-Filestore.journalWrBytes=4096\n"
       "osd.0/ceph_bytes-Filestore.queueLenPlus=1\n"},
      /* The latency is the difference to the last reply. */
      {"{\"osd\":{\"op\":18446744073709551615,\"op_latency\":{\"avgcount\":4,"
       "\"sum\":4.0,\"avgtime\":1},\"numpg\":1.5e1}}",
       0,
       "osd.0/ceph_rate-Osd.op=-1\n"
       "osd.0/ceph_latency-Osd.opLatency=0.5\n"
       "osd.0/ceph_bytes-Osd.numpg=15\n"},
      /* another order, and white space */
      {"\n{ \"osd\" : { \"numpg\" : -0.25 ,\t\"op\" : 9 } }\n", 0,
       "osd.0/ceph_bytes-Osd.numpg=-0.25\n"
       "osd.0/ceph_rate-Osd.op=9\n"},
      /* only numbers are used */
      {"{\"osd\":{\"op\":\"7\",\"numpg\":null,\"x\":true,\"y\":[],\"z\":{}}}",
       0, ""},
      {"{}", 0, ""},
      /* Unknown counters abort processing. */
      {"{\"osd\":{\"op\":1,\"new\":2,\"numpg\":3}}", 1,
       "osd.0/ceph_rate-Osd.op=1\n"},
      /* invalid replies */
      {"", 1, ""},
      {"error", 1, ""},
      {"{\"osd\":", 1, ""},
      {"{\"osd\":{\"numpg\":4", 1, ""},
      {"{\"osd\":{}}}", 1, ""},
  };

  struct ceph_daemon *d = calloc(1, sizeof(*d));
  CHECK_NOT_NULL(d);
  sstrncpy(d->name, "osd.0", sizeof(d->name));

  CHECK_ZERO(test_reply(d, ASOK_REQ_SCHEMA, schema));
  EXPECT_EQ_INT(5, d->ds_num);

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    EXPECT_EQ_INT(cases[i].want_status,
                  test_reply(d, ASOK_REQ_DATA, cases[i].data) != 0);
    EXPECT_EQ_STR(cases[i].want, test_output);
  }

  long_run_latency_avg = 1;
  CHECK_ZERO(test_reply(d, ASOK_REQ_DATA, cases[0].data));
  EXPECT_EQ_STR("osd.0/ceph_rate-Osd.op=7\n"
                "osd.0/ceph_latency-Osd.opLatency=1.5\n"
                "osd.0/ceph_bytes-Osd.numpg=42\n"
                "osd.0/ceph_rate-Filestore.journalWrBytes=4096\n"
                "osd.0/ceph_bytes-Filestore.queueLenPlus=1\n",
                test_output);
  long_run_latency_avg = 0;

  ceph_daemon_free(d);
  return 0;
}

int main(void) {
  RUN_TEST(traverse_json);
  RUN_TEST(parse_keys);
  RUN_TEST(traverse_json_long_number);
  RUN_TEST(traverse_json_no_key);
  RUN_TEST(last_avg_unknown_counter);
  RUN_TEST(schema_and_data);

  END_TEST;
}
