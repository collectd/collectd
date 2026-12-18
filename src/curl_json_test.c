/**
 * collectd - src/curl_json.c
 * Copyright (C) 2017  Florian octo Forster
 *
 * Licensed under the same terms and conditions as src/curl_json.c.
 *
 * Authors:
 *   Florian octo Forster <octo at collectd.org>
 **/

#include "curl_json.c"

#include "testing.h"

static void test_submit(cj_t *db, cj_key_t *key, value_t *value) {
  /* hack: we repurpose db->curl to store received values. */
  c_avl_tree_t *values = (void *)db->curl;

  value_t *value_copy = calloc(1, sizeof(*value_copy));
  memmove(value_copy, value, sizeof(*value_copy));

  assert(c_avl_insert(values, key->path, value_copy) == 0);
}

static derive_t test_metric(cj_t *db, char const *path) {
  c_avl_tree_t *values = (void *)db->curl;

  value_t *ret = NULL;
  if (c_avl_get(values, path, (void *)&ret) == 0) {
    return ret->derive;
  }

  return -1;
}

static cj_t *test_setup(char *json, char *key_path) {
  cj_t *db = calloc(1, sizeof(*db));
  db->yajl = yajl_alloc(&ycallbacks,
#if HAVE_YAJL_V2
                        /* alloc funcs = */ NULL,
#else
                        /* alloc funcs = */ NULL, NULL,
#endif
                        /* context = */ (void *)db);

  /* hack; see above. */
  db->curl = (void *)cj_avl_create();

  cj_key_t *key = calloc(1, sizeof(*key));
  key->path = strdup(key_path);
  key->type = strdup("MAGIC");

  assert(cj_append_key(db, key) == 0);

  cj_tree_entry_t root = {0};
  root.type = TREE;
  root.tree = db->tree;
  db->state[0].entry = &root;

  cj_curl_callback(json, strlen(json), 1, db);
#if HAVE_YAJL_V2
  yajl_complete_parse(db->yajl);
#else
  yajl_parse_complete(db->yajl);
#endif

  db->state[0].entry = NULL;

  return db;
}

static void test_teardown(cj_t *db) {
  c_avl_tree_t *values = (void *)db->curl;
  db->curl = NULL;

  void *key;
  void *value;
  while (c_avl_pick(values, &key, &value) == 0) {
    /* key will be freed by cj_free. */
    free(value);
  }
  c_avl_destroy(values);

  yajl_free(db->yajl);
  db->yajl = NULL;

  cj_free(db);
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
      {"{\"a\":{\"b\":{\"c\":123}}", "a/b/c", 123},
      {"{\"x\":{\"y\":{\"z\":789}}", "x/*/z", 789},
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
    cj_t *db = test_setup(cases[i].json, cases[i].key_path);

    EXPECT_EQ_INT(cases[i].want, test_metric(db, cases[i].key_path));

    test_teardown(db);
  }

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

    cj_t *db = test_setup(json, key);
    EXPECT_EQ_INT(cases[i].want, test_metric(db, key));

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

  cj_t *db = test_setup(json, "foo");
  EXPECT_EQ_INT(42, test_metric(db, "foo"));

  test_teardown(db);
  free(json);
  return 0;
}

int main(void) {
  cj_submit = test_submit;

  RUN_TEST(parse);
  RUN_TEST(init_value_list);
  RUN_TEST(long_tokens);

  END_TEST;
}
