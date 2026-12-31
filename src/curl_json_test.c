/**
 * collectd - src/curl_json.c
 * Copyright (C) 2017  Florian octo Forster
 *
 * Licensed under the same terms and conditions as src/curl_json.c.
 *
 * Authors:
 *   Florian octo Forster <octo at collectd.org>
 **/

#include <stdarg.h>

#include <curl/curl.h>

#undef curl_easy_getinfo
#undef curl_easy_setopt

static void test_curl_easy_cleanup(CURL *curl);
static CURLcode test_curl_easy_getinfo(CURL *curl, CURLINFO info, ...);
static CURL *test_curl_easy_init(void);
static CURLcode test_curl_easy_perform(CURL *curl);
static CURLcode test_curl_easy_setopt(CURL *curl, CURLoption option, ...);

#define curl_easy_cleanup test_curl_easy_cleanup
#define curl_easy_getinfo test_curl_easy_getinfo
#define curl_easy_init test_curl_easy_init
#define curl_easy_perform test_curl_easy_perform
#define curl_easy_setopt test_curl_easy_setopt

#include "collectd.h"

#include "plugin.h"

static data_set_t const *test_get_ds(char const *name);
#define plugin_get_ds test_get_ds

/* large enough for the "long_tokens" test */
#define CJ_MAX_REPLY_SIZE (33 * 1024 * 1024)

#include "curl_json.c"

#include "testing.h"

typedef struct {
  CURLcode perform_result;
  const char *perform_error;
  const char *response_body;
  long response_code;
  size_t chunk_size;
} test_curl_spec_t;

typedef struct {
  int id;
  int cleanup_calls;
  int perform_calls;

  CURLcode perform_result;
  const char *perform_error;
  const char *response_body;
  long response_code;
  size_t chunk_size;

  char *url;
  char *effective_url;
  char *error_buffer;
  void *write_data;
  curl_write_callback write_function;

  bool saw_error_buffer;
  bool saw_ipresolve;
  bool saw_timeout_ms;
  bool saw_url;
  bool saw_write_data;

  long ipresolve;
  long timeout_ms;
} test_curl_handle_t;

static struct {
  int cleanup_calls;
  int fail_init_call;
  int getinfo_calls;
  int init_calls;
  int setopt_calls;
  int unexpected_getinfo_calls;
  int unexpected_init_calls;
  int unexpected_setopt_calls;

  test_curl_spec_t specs[8];
  size_t specs_num;
  test_curl_handle_t *handles[8];
} test_curl;

static c_avl_tree_t *submitted_values;

static test_curl_handle_t *test_curl_handle(CURL *curl) {
  return (test_curl_handle_t *)curl;
}

static test_curl_handle_t *test_handle_at(size_t index) {
  if (index >= STATIC_ARRAY_SIZE(test_curl.handles))
    return NULL;
  return test_curl.handles[index];
}

static void test_curl_reset(void) {
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(test_curl.handles); i++) {
    free(test_curl.handles[i]);
    test_curl.handles[i] = NULL;
  }

  memset(&test_curl, 0, sizeof(test_curl));
}

static void test_values_reset(void) {
  if (submitted_values == NULL)
    return;

  void *key = NULL;
  void *value = NULL;
  while (c_avl_pick(submitted_values, &key, &value) == 0) {
    /* key belongs to cj_free(). */
    free(value);
  }
  c_avl_destroy(submitted_values);
  submitted_values = NULL;
}

static void test_prepare(void) {
  test_values_reset();
  test_curl_reset();

  submitted_values = cj_avl_create();
  assert(submitted_values != NULL);
}

static void test_submit(cj_t *db, cj_key_t *key, value_t *value) {
  value_t *value_copy = calloc(1, sizeof(*value_copy));

  assert(db != NULL);
  assert(key != NULL);
  assert(value != NULL);
  assert(submitted_values != NULL);
  assert(value_copy != NULL);

  *value_copy = *value;
  assert(c_avl_insert(submitted_values, key->path, value_copy) == 0);
}

static derive_t test_metric(char const *path) {
  value_t *ret = NULL;

  if ((submitted_values != NULL) &&
      (c_avl_get(submitted_values, path, (void *)&ret) == 0)) {
    return ret->derive;
  }

  return -1;
}

static int test_read(cj_t *db) {
  user_data_t ud = {
      .data = db,
  };

  return cj_read(&ud);
}

static cj_t *test_read_setup(char const *key_path) {
  cj_t *db = calloc(1, sizeof(*db));
  cj_key_t *key = calloc(1, sizeof(*key));

  assert(db != NULL);
  assert(key != NULL);

  db->url = strdup("http://example.invalid:18080/metrics.json");
  db->instance = strdup("default");
  db->address_family = CURL_IPRESOLVE_V4;
  db->timeout = 1234;
  assert(db->url != NULL);
  assert(db->instance != NULL);

  key->path = strdup(key_path);
  key->type = strdup("MAGIC");
  assert(key->path != NULL);
  assert(key->type != NULL);
  assert(cj_append_key(db, key) == 0);
  assert(cj_init_curl(db) == 0);

  return db;
}

static void test_teardown(cj_t *db) {
  if (db == NULL)
    return;

  test_values_reset();
  cj_free(db);
  test_curl_reset();
}

/* Read a JSON document, which the server sends in chunks of the given size. */
static cj_t *test_parse_setup(char const *json, char const *key_path,
                              size_t chunk_size) {
  test_curl.specs[0] = (test_curl_spec_t){
      .response_body = json,
      .chunk_size = chunk_size,
  };
  test_curl.specs_num = 1;
  return test_read_setup(key_path);
}

static CURL *test_curl_easy_init(void) {
  int call = ++test_curl.init_calls;

  if (test_curl.fail_init_call == call)
    return NULL;

  if ((size_t)call > STATIC_ARRAY_SIZE(test_curl.handles)) {
    test_curl.unexpected_init_calls++;
    return NULL;
  }

  test_curl_handle_t *handle = calloc(1, sizeof(*handle));
  assert(handle != NULL);

  handle->id = call;
  handle->perform_result = CURLE_OK;
  handle->response_code = 200;

  if ((size_t)call <= test_curl.specs_num) {
    test_curl_spec_t *spec = &test_curl.specs[call - 1];

    handle->perform_result = spec->perform_result;
    handle->perform_error = spec->perform_error;
    handle->response_body = spec->response_body;
    handle->chunk_size = spec->chunk_size;
    if (spec->response_code != 0)
      handle->response_code = spec->response_code;
  }

  test_curl.handles[call - 1] = handle;
  return (CURL *)handle;
}

static CURLcode test_curl_easy_setopt(CURL *curl, CURLoption option, ...) {
  va_list ap;
  test_curl_handle_t *handle = test_curl_handle(curl);

  assert(handle != NULL);

  test_curl.setopt_calls++;

  va_start(ap, option);
  switch (option) {
  case CURLOPT_NOSIGNAL:
  case CURLOPT_FOLLOWLOCATION:
  case CURLOPT_MAXREDIRS:
  case CURLOPT_HTTPAUTH:
  case CURLOPT_SSL_VERIFYPEER:
  case CURLOPT_SSL_VERIFYHOST:
    (void)va_arg(ap, long);
    break;
  case CURLOPT_WRITEFUNCTION:
    handle->write_function = va_arg(ap, curl_write_callback);
    break;
  case CURLOPT_WRITEDATA:
    handle->write_data = va_arg(ap, void *);
    handle->saw_write_data = true;
    break;
  case CURLOPT_USERAGENT:
#ifdef HAVE_CURLOPT_USERNAME
  case CURLOPT_USERNAME:
  case CURLOPT_PASSWORD:
#endif
  case CURLOPT_USERPWD:
  case CURLOPT_CAINFO:
  case CURLOPT_POSTFIELDS:
    (void)va_arg(ap, char *);
    break;
  case CURLOPT_ERRORBUFFER:
    handle->error_buffer = va_arg(ap, char *);
    handle->saw_error_buffer = true;
    break;
  case CURLOPT_HTTPHEADER:
    (void)va_arg(ap, struct curl_slist *);
    break;
  case CURLOPT_IPRESOLVE:
    handle->ipresolve = va_arg(ap, long);
    handle->saw_ipresolve = true;
    break;
#ifdef HAVE_CURLOPT_TIMEOUT_MS
  case CURLOPT_TIMEOUT_MS:
    handle->timeout_ms = va_arg(ap, long);
    handle->saw_timeout_ms = true;
    break;
#endif
  case CURLOPT_URL:
    handle->url = va_arg(ap, char *);
    handle->saw_url = true;
    break;
  default:
    test_curl.unexpected_setopt_calls++;
    va_end(ap);
    return CURLE_UNKNOWN_OPTION;
  }
  va_end(ap);

  return CURLE_OK;
}

static CURLcode test_curl_easy_perform(CURL *curl) {
  test_curl_handle_t *handle = test_curl_handle(curl);

  assert(handle != NULL);

  handle->perform_calls++;

  if (handle->perform_result != CURLE_OK) {
    if (handle->error_buffer != NULL) {
      ssnprintf(handle->error_buffer, CURL_ERROR_SIZE, "%s",
                (handle->perform_error != NULL) ? handle->perform_error
                                                : "mock perform failure");
    }
    return handle->perform_result;
  }

  if ((handle->write_function != NULL) && (handle->response_body != NULL)) {
    size_t remaining = strlen(handle->response_body);
    char const *ptr = handle->response_body;
    while (remaining > 0) {
      size_t len = remaining;
      if ((handle->chunk_size != 0) && (len > handle->chunk_size))
        len = handle->chunk_size;

      size_t written =
          handle->write_function((void *)ptr, 1, len, handle->write_data);
      if (written != len) {
        ssnprintf(handle->error_buffer, CURL_ERROR_SIZE,
                  "mock write callback failure");
        return CURLE_WRITE_ERROR;
      }
      ptr += len;
      remaining -= len;
    }
  }

  return CURLE_OK;
}

static CURLcode test_curl_easy_getinfo(CURL *curl, CURLINFO info, ...) {
  va_list ap;
  test_curl_handle_t *handle = test_curl_handle(curl);

  assert(handle != NULL);

  test_curl.getinfo_calls++;

  va_start(ap, info);
  switch (info) {
  case CURLINFO_EFFECTIVE_URL: {
    char **url = va_arg(ap, char **);
    *url =
        (handle->effective_url != NULL) ? handle->effective_url : handle->url;
  } break;
  case CURLINFO_RESPONSE_CODE: {
    long *response_code = va_arg(ap, long *);
    *response_code = handle->response_code;
  } break;
  default:
    test_curl.unexpected_getinfo_calls++;
    va_end(ap);
    return CURLE_UNKNOWN_OPTION;
  }
  va_end(ap);

  return CURLE_OK;
}

static void test_curl_easy_cleanup(CURL *curl) {
  test_curl_handle_t *handle = test_curl_handle(curl);

  assert(handle != NULL);

  handle->cleanup_calls++;
  test_curl.cleanup_calls++;
}

DEF_TEST(parse) {
  struct {
    char *json;
    char *key_path;
    derive_t want;
  } cases[] = {
      /* simple map */
      {"{\"foo\":42,\"bar\":23}", "foo", 42},
      {"{\"foo\":42,\"bar\":23}", "bar", 23},
      /* nested map */
      {"{\"a\":{\"b\":{\"c\":123}}}", "a/b/c", 123},
      {"{\"x\":{\"y\":{\"z\":789}}}", "x/*/z", 789},
      /* simple array */
      {"[10,11,12,13]", "0", 10},
      {"[10,11,12,13]", "1", 11},
      {"[10,11,12,13]", "2", 12},
      {"[10,11,12,13]", "3", 13},
      /* array index after non-numeric entry */
      {"[true,11]", "1", 11},
      {"[null,11]", "1", 11},
      {"[\"s\",11]", "1", 11},
      {"[{\"k\":\"v\"},11]", "1", 11},
      {"[[0,1,2],11]", "1", 11},
      /* nested array */
      {"[[0,1,2],[3,4,5],[6,7,8]]", "0/0", 0},
      {"[[0,1,2],[3,4,5],[6,7,8]]", "0/1", 1},
      {"[[0,1,2],[3,4,5],[6,7,8]]", "0/2", 2},
      {"[[0,1,2],[3,4,5],[6,7,8]]", "1/0", 3},
      {"[[0,1,2],[3,4,5],[6,7,8]]", "1/1", 4},
      {"[[0,1,2],[3,4,5],[6,7,8]]", "1/2", 5},
      {"[[0,1,2],[3,4,5],[6,7,8]]", "2/0", 6},
      {"[[0,1,2],[3,4,5],[6,7,8]]", "2/1", 7},
      {"[[0,1,2],[3,4,5],[6,7,8]]", "2/2", 8},
      /* testcase from #2266 */
      {"{\"a\":[[10,11,12,13,14]]}", "a/0/0", 10},
      {"{\"a\":[[10,11,12,13,14]]}", "a/0/1", 11},
      {"{\"a\":[[10,11,12,13,14]]}", "a/0/2", 12},
      {"{\"a\":[[10,11,12,13,14]]}", "a/0/3", 13},
      {"{\"a\":[[10,11,12,13,14]]}", "a/0/4", 14},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    test_prepare();

    cj_t *db = test_parse_setup(cases[i].json, cases[i].key_path, 0);
    CHECK_ZERO(test_read(db));
    EXPECT_EQ_INT(cases[i].want, test_metric(cases[i].key_path));

    test_teardown(db);
  }

  return 0;
}

DEF_TEST(recreate_after_resolve_failure) {
  test_prepare();

  test_curl.specs[0] = (test_curl_spec_t){
      .perform_result = CURLE_COULDNT_RESOLVE_HOST,
      .perform_error = "mock resolve failure",
  };
  test_curl.specs[1] = (test_curl_spec_t){
      .perform_result = CURLE_OK,
      .response_body = "{\"value\":1}",
      .response_code = 200,
  };
  test_curl.specs_num = 2;

  cj_t *db = test_read_setup("value");

  EXPECT_EQ_INT(-1, test_read(db));
  EXPECT_EQ_INT(2, test_curl.init_calls);
  EXPECT_EQ_INT(1, test_curl.cleanup_calls);
  EXPECT_EQ_PTR((void *)test_handle_at(1), db->curl);

  test_curl_handle_t *initial = test_handle_at(0);
  test_curl_handle_t *replacement = test_handle_at(1);
  CHECK_NOT_NULL(initial);
  CHECK_NOT_NULL(replacement);

  EXPECT_EQ_INT(0, test_read(db));
  EXPECT_EQ_INT(1, test_metric("value"));
  EXPECT_EQ_INT(1, initial->cleanup_calls);
  EXPECT_EQ_INT(1, replacement->perform_calls);
  EXPECT_EQ_INT(0, test_curl.unexpected_init_calls);
  EXPECT_EQ_INT(0, test_curl.unexpected_setopt_calls);
  EXPECT_EQ_INT(0, test_curl.unexpected_getinfo_calls);

  test_teardown(db);
  return 0;
}

DEF_TEST(recreate_after_proxy_resolve_failure) {
  test_prepare();

  test_curl.specs[0] = (test_curl_spec_t){
      .perform_result = CURLE_COULDNT_RESOLVE_PROXY,
      .perform_error = "mock proxy resolve failure",
  };
  test_curl.specs[1] = (test_curl_spec_t){
      .perform_result = CURLE_OK,
      .response_body = "{\"value\":1}",
      .response_code = 200,
  };
  test_curl.specs_num = 2;

  cj_t *db = test_read_setup("value");

  EXPECT_EQ_INT(-1, test_read(db));
  EXPECT_EQ_INT(2, test_curl.init_calls);
  EXPECT_EQ_INT(1, test_curl.cleanup_calls);
  EXPECT_EQ_PTR((void *)test_handle_at(1), db->curl);

  test_curl_handle_t *replacement = test_handle_at(1);
  CHECK_NOT_NULL(replacement);

  EXPECT_EQ_INT(0, test_read(db));
  EXPECT_EQ_INT(1, test_metric("value"));
  EXPECT_EQ_INT(1, replacement->perform_calls);
  EXPECT_EQ_INT(0, test_curl.unexpected_init_calls);
  EXPECT_EQ_INT(0, test_curl.unexpected_setopt_calls);
  EXPECT_EQ_INT(0, test_curl.unexpected_getinfo_calls);

  test_teardown(db);
  return 0;
}

DEF_TEST(non_resolution_failure_keeps_handle) {
  test_prepare();

  test_curl.specs[0] = (test_curl_spec_t){
      .perform_result = CURLE_COULDNT_CONNECT,
      .perform_error = "mock connect failure",
  };
  test_curl.specs_num = 1;

  cj_t *db = test_read_setup("value");
  void *first_handle = db->curl;

  EXPECT_EQ_INT(-1, test_read(db));
  EXPECT_EQ_INT(1, test_curl.init_calls);
  EXPECT_EQ_INT(0, test_curl.cleanup_calls);
  EXPECT_EQ_PTR(first_handle, db->curl);
  test_curl_handle_t *initial = test_handle_at(0);
  CHECK_NOT_NULL(initial);
  EXPECT_EQ_INT(1, initial->perform_calls);
  EXPECT_EQ_INT(0, test_curl.unexpected_init_calls);
  EXPECT_EQ_INT(0, test_curl.unexpected_setopt_calls);
  EXPECT_EQ_INT(0, test_curl.unexpected_getinfo_calls);

  test_teardown(db);
  return 0;
}

DEF_TEST(recreate_failure_recovers_on_next_read) {
  test_prepare();

  test_curl.specs[0] = (test_curl_spec_t){
      .perform_result = CURLE_COULDNT_RESOLVE_HOST,
      .perform_error = "mock resolve failure",
  };
  test_curl.specs[2] = (test_curl_spec_t){
      .perform_result = CURLE_OK,
      .response_body = "{\"value\":1}",
      .response_code = 200,
  };
  test_curl.specs_num = 3;
  test_curl.fail_init_call = 2;

  cj_t *db = test_read_setup("value");

  EXPECT_EQ_INT(-1, test_read(db));
  EXPECT_EQ_INT(2, test_curl.init_calls);
  EXPECT_EQ_INT(1, test_curl.cleanup_calls);
  EXPECT_EQ_PTR(NULL, db->curl);

  test_curl.fail_init_call = 0;

  EXPECT_EQ_INT(0, test_read(db));
  EXPECT_EQ_INT(3, test_curl.init_calls);
  EXPECT_EQ_PTR((void *)test_handle_at(2), db->curl);
  test_curl_handle_t *replacement = test_handle_at(2);
  CHECK_NOT_NULL(replacement);
  EXPECT_EQ_INT(1, test_metric("value"));
  EXPECT_EQ_INT(0, test_curl.unexpected_init_calls);
  EXPECT_EQ_INT(0, test_curl.unexpected_setopt_calls);
  EXPECT_EQ_INT(0, test_curl.unexpected_getinfo_calls);

  test_teardown(db);
  return 0;
}

DEF_TEST(recreated_handle_reapplies_options) {
  test_prepare();

  test_curl.specs[0] = (test_curl_spec_t){
      .perform_result = CURLE_COULDNT_RESOLVE_HOST,
      .perform_error = "mock resolve failure",
  };
  test_curl.specs[1] = (test_curl_spec_t){
      .perform_result = CURLE_OK,
      .response_body = "{\"value\":1}",
      .response_code = 200,
  };
  test_curl.specs_num = 2;

  cj_t *db = test_read_setup("value");

  EXPECT_EQ_INT(-1, test_read(db));

  test_curl_handle_t *replacement = test_handle_at(1);
  CHECK_NOT_NULL(replacement);
  OK(replacement->saw_write_data);
  EXPECT_EQ_PTR(db, replacement->write_data);
  OK(replacement->saw_error_buffer);
  EXPECT_EQ_PTR(db->curl_errbuf, replacement->error_buffer);
  OK(replacement->saw_ipresolve);
  EXPECT_EQ_INT(CURL_IPRESOLVE_V4, replacement->ipresolve);
#ifdef HAVE_CURLOPT_TIMEOUT_MS
  OK(replacement->saw_timeout_ms);
  EXPECT_EQ_INT(1234, replacement->timeout_ms);
#endif
  EXPECT_EQ_INT(0, test_curl.unexpected_init_calls);
  EXPECT_EQ_INT(0, test_curl.unexpected_setopt_calls);
  EXPECT_EQ_INT(0, test_curl.unexpected_getinfo_calls);

  test_teardown(db);
  return 0;
}

DEF_TEST(init_value_list) {
  char long125[126], long126[127], long127[128];
  memset(long125, 'x', sizeof(long125) - 1);
  long125[sizeof(long125) - 1] = 0;
  memset(long126, 'x', sizeof(long126) - 1);
  long126[sizeof(long126) - 1] = 0;
  memset(long127, 'x', sizeof(long127) - 1);
  long127[sizeof(long127) - 1] = 0;

  struct {
    char *names[3];
    int depth;
    char *instance;
    int want_status;
    char *want;
    size_t want_len;
  } cases[] = {
      {{"a", "b", "c"}, 3, NULL, 0, "a-b-c", 5},
      {{"a", "b", "c"}, 3, "override", 0, "override", 8},
      /* exactly DATA_MAX_NAME_LEN-1 bytes: fits */
      {{long125, "x"}, 2, NULL, 0, NULL, DATA_MAX_NAME_LEN - 1},
      /* DATA_MAX_NAME_LEN bytes: too long */
      {{long126, "x"}, 2, NULL, ENOBUFS, NULL, 0},
      /* first component fills the buffer, second would overflow */
      {{long127, long127}, 2, NULL, ENOBUFS, NULL, 0},
      {{long127, long127, long127}, 3, NULL, ENOBUFS, NULL, 0},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    cj_t db = {.instance = "default"};
    cj_key_t key = {.type = "gauge", .instance = cases[i].instance};
    value_t v = {.gauge = 42};
    value_list_t vl = VALUE_LIST_INIT;

    db.depth = cases[i].depth;
    for (int j = 0; j < cases[i].depth; j++) {
      sstrncpy(db.state[j + 1].name, cases[i].names[j],
               sizeof(db.state[j + 1].name));
    }

    EXPECT_EQ_INT(cases[i].want_status, cj_init_value_list(&db, &key, &v, &vl));
    if (cases[i].want_status != 0) {
      continue;
    }

    EXPECT_EQ_INT(cases[i].want_len, strlen(vl.type_instance));
    if (cases[i].want != NULL) {
      EXPECT_EQ_STR(cases[i].want, vl.type_instance);
    }
    EXPECT_EQ_STR("curl_json", vl.plugin);
    EXPECT_EQ_STR("default", vl.plugin_instance);
    EXPECT_EQ_STR("gauge", vl.type);
  }

  return 0;
}

/* test_repeat returns a string consisting of "n" times "c", followed by
 * "suffix". The caller must free the returned string. */
static char *test_repeat(char c, size_t n, char const *suffix) {
  size_t suffix_len = strlen(suffix);
  char *ret = malloc(n + suffix_len + 1);
  assert(ret != NULL);

  memset(ret, c, n);
  memcpy(ret + n, suffix, suffix_len + 1);
  return ret;
}

/* Types used by the tests. "MAGIC" is a derive. */
static data_set_t const *test_get_ds(char const *name) {
  static data_source_t derive = {"value", DS_TYPE_DERIVE, 0.0, NAN};
  static data_source_t gauge = {"value", DS_TYPE_GAUGE, 0.0, NAN};
  static data_source_t counter = {"value", DS_TYPE_COUNTER, 0.0, NAN};
  static data_set_t const sets[] = {
      {"MAGIC", 1, &derive},
      {"gauge", 1, &gauge},
      {"counter", 1, &counter},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(sets); i++) {
    if (strcmp(sets[i].type, name) == 0)
      return sets + i;
  }
  return NULL;
}

DEF_TEST(values) {
  struct {
    char const *json;
    char const *type;
    char const *want; // NULL if no value is submitted
  } cases[] = {
      {"42", "MAGIC", "42"},
      {"0", "MAGIC", "0"},
      {"-17", "MAGIC", "-17"},
      {"9223372036854775807", "MAGIC", "9223372036854775807"},
      {"-9223372036854775808", "MAGIC", "-9223372036854775808"},
      {"18446744073709551615", "counter", "18446744073709551615"},
      {"9223372036854775808", "counter", "9223372036854775808"},
      {"42", "gauge", "42"},
      {"-1", "gauge", "-1"},
      {"1.5", "gauge", "1.5"},
      {"0.1", "gauge", "0.10000000000000001"},
      {"-0.25", "gauge", "-0.25"},
      {"1e3", "gauge", "1000"},
      {"2.5E-1", "gauge", "0.25"},
      {"123456789.123456789", "gauge", "123456789.12345679"},
      {"9007199254740993", "gauge", "9007199254740992"},
      {"1.7976931348623157e308", "gauge", "1.7976931348623157e+308"},
      /* only the integer part of a fraction is used */
      {"1.5", "MAGIC", "1"},
      /* values which are not numbers */
      {"true", "gauge", "1"},
      {"false", "gauge", "0"},
      {"true", "MAGIC", "1"},
      {"null", "gauge", NULL},
      {"null", "MAGIC", NULL},
      {"\"42\"", "MAGIC", "42"},
      {"\" 1.5 \"", "gauge", "1.5"},
      {"\"\\u0034\\u0032\"", "MAGIC", "42"},
      {"\"text\"", "gauge", NULL},
      {"\"\"", "gauge", NULL},
      {"{}", "gauge", NULL},
      {"[]", "gauge", NULL},
      {"{\"a\":1}", "gauge", NULL},
      {"[1]", "gauge", NULL},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s as %s\n", i, cases[i].json, cases[i].type);
    test_prepare();

    char *json = ssnprintf_alloc("{\"value\":%s}", cases[i].json);
    CHECK_NOT_NULL(json);
    cj_t *db = test_parse_setup(json, "value", 0);

    void *entry = NULL;
    CHECK_ZERO(c_avl_get(db->tree, "value", &entry));
    cj_key_t *key = ((cj_tree_entry_t *)entry)->key;
    sfree(key->type);
    key->type = strdup(cases[i].type);

    CHECK_ZERO(test_read(db));

    value_t *value = NULL;
    c_avl_get(submitted_values, "value", (void *)&value);
    char got[64] = "";
    if (value != NULL) {
      switch (test_get_ds(cases[i].type)->ds[0].type) {
      case DS_TYPE_GAUGE:
        ssnprintf(got, sizeof(got), "%.17g", value->gauge);
        break;
      case DS_TYPE_COUNTER:
        ssnprintf(got, sizeof(got), "%" PRIu64, (uint64_t)value->counter);
        break;
      default:
        ssnprintf(got, sizeof(got), "%" PRIi64, value->derive);
      }
    }
    EXPECT_EQ_STR((cases[i].want != NULL) ? cases[i].want : "", got);

    test_teardown(db);
    free(json);
  }

  return 0;
}

/* The result does not depend on how the reply is split into chunks. */
DEF_TEST(chunks) {
  char const *json =
      "\r\n{ \"a\\u00e4\\n\" : [ true , null, { \"b\" : -12345 } ], \"\xf0\x9f"
      "\x98\x80\":\"\xc3\xa4\\ud83d\\ude00\", \"c\": false }\n ";

  for (size_t chunk_size = 1; chunk_size <= strlen(json); chunk_size++) {
    test_prepare();
    cj_t *db = test_parse_setup(json, "a\xc3\xa4\n/2/b", chunk_size);
    CHECK_ZERO(test_read(db));
    EXPECT_EQ_INT(-12345, test_metric("a\xc3\xa4\n/2/b"));
    test_teardown(db);
  }

  return 0;
}

/* Documents without any metric are fine. */
DEF_TEST(no_metrics) {
  char const *cases[] = {
      "{}",   "[]",           "null",
      "true", "\"value\"",    "42",
      "42 ",  " {\"a\":1}\n", "{\"values\":1,\"valu\":2,\"\":3}",
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    for (size_t chunk_size = 0; chunk_size < 2; chunk_size++) {
      printf("## Case %zu: %s\n", i, cases[i]);
      test_prepare();
      cj_t *db = test_parse_setup(cases[i], "value", chunk_size);
      CHECK_ZERO(test_read(db));
      EXPECT_EQ_INT(0, c_avl_size(submitted_values));
      test_teardown(db);
    }
  }

  return 0;
}

DEF_TEST(invalid) {
  char const *cases[] = {
      "",
      " ",
      "text",
      "<html></html>",
      "{",
      "{\"value\"",
      "{\"value\":",
      "{\"value\":1",
      "{\"value\":1,",
      "{\"value\" 1}",
      "{\"value\":1 \"a\":2}",
      "{1:2}",
      "[1 2]",
      "[1}",
      "{\"value\":1}}",
      "{\"value\":1} {}",
      "{\"value\":1} x",
      "{\"value\":x}",
      "{\"value\":\"\\x\"}",
      "{\"value\":\"\\u12\"}",
      "{\"value\":\"\xff\"}",
      "{\"value\":\"\xc3\"}",
      "{\"value\":-}",
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    for (size_t chunk_size = 0; chunk_size < 2; chunk_size++) {
      printf("## Case %zu: %s\n", i, cases[i]);
      test_prepare();
      cj_t *db = test_parse_setup(cases[i], "value", chunk_size);
      EXPECT_EQ_INT(-1, test_read(db));
      /* No metrics are submitted, not even those before the error. */
      EXPECT_EQ_INT(0, c_avl_size(submitted_values));
      test_teardown(db);
    }
  }

  return 0;
}

/* The last value is used if a map contains a key more than once. */
DEF_TEST(duplicate_keys) {
  test_prepare();
  cj_t *db = test_parse_setup("{\"value\":1,\"a\":{},\"value\":2}", "value", 0);
  CHECK_ZERO(test_read(db));
  EXPECT_EQ_INT(2, test_metric("value"));
  test_teardown(db);
  return 0;
}

DEF_TEST(reply_size) {
  struct {
    size_t len;
    int want;
  } cases[] = {
      {CJ_MAX_REPLY_SIZE, 0},
      {CJ_MAX_REPLY_SIZE + 1, -1},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    char *json = test_repeat(' ', cases[i].len - strlen("{}"), "{}");

    test_prepare();
    cj_t *db = test_parse_setup(json, "value", 1000000);
    EXPECT_EQ_INT(cases[i].want, test_read(db));
    test_teardown(db);
    free(json);
  }

  return 0;
}

/* The reply is ignored if the server reports an error. */
DEF_TEST(http_error) {
  test_prepare();
  test_curl.specs[0] = (test_curl_spec_t){
      .response_body = "{\"value\":42}",
      .response_code = 503,
  };
  test_curl.specs_num = 1;
  cj_t *db = test_read_setup("value");
  EXPECT_EQ_INT(-1, test_read(db));
  EXPECT_EQ_INT(0, c_avl_size(submitted_values));
  test_teardown(db);
  return 0;
}

/* Accept a connection, and send the reply in several parts. */
static void *test_server_thread(void *arg) {
  int listen_fd = *(int *)arg;
  char const *parts[] = {"{\"a\":[1,2", "3],", "\"value\":42", "}\n"};

  int fd = accept(listen_fd, NULL, NULL);
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(parts); i++) {
    if (swrite(fd, parts[i], strlen(parts[i])) != 0)
      break;
    usleep(1000);
  }
  close(fd);
  return NULL;
}

DEF_TEST(socket) {
  test_prepare();

  char dir[] = "/tmp/collectd-curl_json-test.XXXXXX";
  CHECK_NOT_NULL(mkdtemp(dir));
  struct sockaddr_un sa = {.sun_family = AF_UNIX};
  ssnprintf(sa.sun_path, sizeof(sa.sun_path), "%s/sock", dir);

  int fd = socket(AF_UNIX, SOCK_STREAM, 0);
  CHECK_ZERO(bind(fd, (void *)&sa, sizeof(sa)));
  CHECK_ZERO(listen(fd, 1));
  pthread_t thread;
  CHECK_ZERO(pthread_create(&thread, NULL, test_server_thread, &fd));

  cj_t *db = test_read_setup("value");
  sfree(db->url);
  db->sock = strdup(sa.sun_path);

  int status = test_read(db);
  pthread_join(thread, NULL);
  close(fd);
  unlink(sa.sun_path);
  rmdir(dir);

  EXPECT_EQ_INT(0, status);
  EXPECT_EQ_INT(42, test_metric("value"));

  test_teardown(db);
  return 0;
}

/* A failed read does not affect the next one. */
DEF_TEST(read_after_failure) {
  test_prepare();
  cj_t *db = test_parse_setup("{\"a\":[{\"value\":", "value", 0);
  EXPECT_EQ_INT(-1, test_read(db));

  test_handle_at(0)->response_body = "{\"value\":42}";
  CHECK_ZERO(test_read(db));
  EXPECT_EQ_INT(42, test_metric("value"));

  test_teardown(db);
  return 0;
}

DEF_TEST(depth) {
  struct {
    size_t depth;
    int want;
  } cases[] = {{1, 0},
               {100, 0},
               {JSON_PARSER_MAX_DEPTH - 1, 0},
               {JSON_PARSER_MAX_DEPTH, -1},
               {100000, -1}};

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    char *json = malloc(2 * cases[i].depth + 1);
    CHECK_NOT_NULL(json);
    memset(json, '[', cases[i].depth);
    memset(json + cases[i].depth, ']', cases[i].depth);
    json[2 * cases[i].depth] = '\0';

    test_prepare();
    cj_t *db = test_parse_setup(json, "value", 0);
    EXPECT_EQ_INT(cases[i].want, test_read(db));
    test_teardown(db);
    free(json);
  }

  return 0;
}

DEF_TEST(long_tokens) {
  struct {
    size_t key_len;
    size_t value_len;
    derive_t want;
  } cases[] = {
      /* longest key that fits */
      {CJ_BUFFER_SIZE - 1, 2, 42},
      /* key too long: ignored */
      {CJ_BUFFER_SIZE, 2, -1},
      /* longest value that fits */
      {3, CJ_BUFFER_SIZE - 1, 42},
      /* value too long: ignored */
      {3, CJ_BUFFER_SIZE, -1},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    char *key = test_repeat('k', cases[i].key_len, "");
    char *value = test_repeat(' ', cases[i].value_len - 2, "42");

    char *json = ssnprintf_alloc("{\"%s\":\"%s\"}", key, value);
    CHECK_NOT_NULL(json);

    test_prepare();
    cj_t *db = test_parse_setup(json, key, 0);
    CHECK_ZERO(test_read(db));
    EXPECT_EQ_INT(cases[i].want, test_metric(key));

    test_teardown(db);
    free(json);
    free(value);
    free(key);
  }

  /* Tokens larger than the thread's stack are skipped, and parsing continues
   * with the next key. */
  char *token = test_repeat('x', 16 * 1024 * 1024, "");
  char *json =
      ssnprintf_alloc("{\"%s\":1,\"s\":\"%s\",\"foo\":42}", token, token);
  CHECK_NOT_NULL(json);
  free(token);

  test_prepare();
  cj_t *db = test_parse_setup(json, "foo", CURL_MAX_WRITE_SIZE);
  CHECK_ZERO(test_read(db));
  EXPECT_EQ_INT(42, test_metric("foo"));

  test_teardown(db);
  free(json);
  return 0;
}

int main(void) {
  cj_submit = test_submit;

  RUN_TEST(parse);
  RUN_TEST(values);
  RUN_TEST(chunks);
  RUN_TEST(no_metrics);
  RUN_TEST(invalid);
  RUN_TEST(duplicate_keys);
  RUN_TEST(reply_size);
  RUN_TEST(http_error);
  RUN_TEST(socket);
  RUN_TEST(read_after_failure);
  RUN_TEST(depth);
  RUN_TEST(recreate_after_resolve_failure);
  RUN_TEST(recreate_after_proxy_resolve_failure);
  RUN_TEST(non_resolution_failure_keeps_handle);
  RUN_TEST(recreate_failure_recovers_on_next_read);
  RUN_TEST(recreated_handle_reapplies_options);
  RUN_TEST(init_value_list);
  RUN_TEST(long_tokens);

  test_values_reset();
  test_curl_reset();

  END_TEST;
}
