/**
 * collectd - src/utils/json/json_parser_test.c
 * Copyright (C) 2026       Bernd Zeimetz
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 **/

#include "collectd.h"

#include "testing.h"
#include "utils/common/common.h"
#include "utils/json/json_parser.h"

DEF_TEST(parse) {
  struct {
    char const *json;
    char const *want; // NULL if the document is not valid
  } cases[] = {
      {"{}", "{}"},
      {"[]", "[]"},
      {" \t\r\n{ \"a\" : [ 1 , -2.50 , \"b\" , true , false , null ] } \n",
       "{\"a\":[1,-2.50,\"b\",true,false,null]}"},
      /* The root may have any type. */
      {"null", "null"},
      {"null ", "null"},
      {"true", "true"},
      {"42", "42"},
      {" 42 ", "42"},
      {"1.5e3", "1.5e3"},
      {"\"text\"", "\"text\""},
      /* strings */
      {"\"\\\"\\\\\\/\\b\\f\\n\\r\\t\\u00e4\\ud83d\\ude00\"",
       "\"\\\"\\\\/\\b\\f\\n\\r\\t\xc3\xa4\xf0\x9f\x98\x80\""},
      {"\"\xc3\xa4\xf0\x9f\x98\x80\"", "\"\xc3\xa4\xf0\x9f\x98\x80\""},
      /* numbers: the text of a floating point number is preserved */
      {"[0,-1,9223372036854775807,-9223372036854775808,18446744073709551615]",
       "[0,-1,9223372036854775807,-9223372036854775808,18446744073709551615]"},
      {"[0.1,1E-2,1.7976931348623157e308]",
       "[0.1,1E-2,1.7976931348623157e308]"},
      /* Integers which are out of range are limited to it. */
      {"[99999999999999999999,-99999999999999999999]",
       "[18446744073709551615,-9223372036854775808]"},
      /* the last of several members is used */
      {"{\"a\":1,\"a\":2}", "{\"a\":2}"},
      /* invalid documents */
      {"", NULL},
      {" ", NULL},
      {"x", NULL},
      {"nul", NULL},
      {"-", NULL},
      {"\"a", NULL},
      {"{", NULL},
      {"{\"a\"", NULL},
      {"{\"a\":", NULL},
      {"{\"a\":1", NULL},
      {"{\"a\":1,", NULL},
      {"{\"a\" 1}", NULL},
      {"{1:1}", NULL},
      {"[1", NULL},
      {"[1 2]", NULL},
      {"[1}", NULL},
      {"{} {}", NULL},
      {"{}}", NULL},
      {"1 2", NULL},
      {"null null", NULL},
      {"\"\\x\"", NULL},
      {"\"\\u12\"", NULL},
      {"\"\xff\"", NULL},
      {"\"\xc3\"", NULL},
      {"\"\xc3", NULL},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].json);

    /* Copied so that valgrind detects reads after the end. */
    size_t len = strlen(cases[i].json);
    char *data = malloc((len != 0) ? len : 1);
    CHECK_NOT_NULL(data);
    memcpy(data, cases[i].json, len);

    json_object *root = (void *)&root;
    char errbuf[256] = "";
    int status = json_parser_parse(data, len, &root, errbuf, sizeof(errbuf));
    free(data);

    if (cases[i].want != NULL) {
      EXPECT_EQ_INT(0, status);
      EXPECT_EQ_STR("", errbuf);
      EXPECT_EQ_STR(
          cases[i].want,
          json_object_to_json_string_ext(
              root, JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE));
      json_object_put(root);
    } else {
      EXPECT_EQ_INT(EINVAL, status);
      EXPECT_EQ_PTR(NULL, root);
      OK(errbuf[0] != '\0');
    }
  }

  return 0;
}

DEF_TEST(parse_no_text) {
  json_object *root = NULL;
  char errbuf[256];

  EXPECT_EQ_INT(EINVAL,
                json_parser_parse(NULL, 0, &root, errbuf, sizeof(errbuf)));
  /* null bytes do not terminate the document */
  EXPECT_EQ_INT(EINVAL,
                json_parser_parse("{}\0", 3, &root, errbuf, sizeof(errbuf)));
  EXPECT_EQ_INT(EINVAL,
                json_parser_parse("1\0002", 3, &root, errbuf, sizeof(errbuf)));
  EXPECT_EQ_INT(EINVAL,
                json_parser_parse("[\0]", 3, &root, errbuf, sizeof(errbuf)));
  EXPECT_EQ_PTR(NULL, root);
  return 0;
}

DEF_TEST(parse_depth) {
  struct {
    size_t depth;
    int want;
  } cases[] = {
      {1, 0},
      {JSON_PARSER_MAX_DEPTH - 1, 0},
      {JSON_PARSER_MAX_DEPTH + 1, EINVAL},
      {100000, EINVAL},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    size_t len = 2 * cases[i].depth;
    char *data = malloc(len);
    CHECK_NOT_NULL(data);
    memset(data, '[', cases[i].depth);
    memset(data + cases[i].depth, ']', cases[i].depth);

    json_object *root = NULL;
    char errbuf[256];
    EXPECT_EQ_INT(cases[i].want,
                  json_parser_parse(data, len, &root, errbuf, sizeof(errbuf)));
    json_object_put(root);
    free(data);
  }

  return 0;
}

DEF_TEST(find) {
  char const *json = "{\"a\":{\"b\":{\"c\":42},\"n\":null},\"s\":\"text\"}";
  json_object *root = NULL;
  char errbuf[256];
  CHECK_ZERO(
      json_parser_parse(json, strlen(json), &root, errbuf, sizeof(errbuf)));

#define PATH(...) ((char const *[]){__VA_ARGS__, NULL})
  EXPECT_EQ_INT(42, json_object_get_int(json_parser_find(
                        root, PATH("a", "b", "c"), json_type_int)));
  EXPECT_EQ_STR("text", json_object_get_string(json_parser_find(
                            root, PATH("s"), json_type_string)));
  EXPECT_EQ_PTR(
      root, json_parser_find(root, (char const *[]){NULL}, json_type_object));

  EXPECT_EQ_PTR(NULL,
                json_parser_find(root, PATH("a", "b", "c"), json_type_string));
  EXPECT_EQ_PTR(NULL, json_parser_find(root, PATH("a", "x"), json_type_int));
  EXPECT_EQ_PTR(NULL,
                json_parser_find(root, PATH("a", "n", "x"), json_type_int));
  EXPECT_EQ_PTR(NULL, json_parser_find(root, PATH("s", "x"), json_type_int));
  EXPECT_EQ_PTR(NULL, json_parser_find(NULL, PATH("a"), json_type_int));

  json_object_put(root);
  return 0;
}

DEF_TEST(string) {
  json_object *root = NULL;
  char errbuf[256];
  char const *json = "[\"text\",\"\",42,null,true,[],{}]";
  CHECK_ZERO(
      json_parser_parse(json, strlen(json), &root, errbuf, sizeof(errbuf)));

  EXPECT_EQ_STR("text", json_parser_string(json_object_array_get_idx(root, 0)));
  EXPECT_EQ_STR("", json_parser_string(json_object_array_get_idx(root, 1)));
  for (size_t i = 2; i < json_object_array_length(root); i++)
    OK(json_parser_string(json_object_array_get_idx(root, i)) == NULL);

  json_object_put(root);
  return 0;
}

DEF_TEST(int64) {
  struct {
    char const *json;
    int want_status;
    int64_t want;
  } cases[] = {
      {"0", 0, 0},
      {"-42", 0, -42},
      {"9223372036854775807", 0, INT64_MAX},
      {"-9223372036854775807", 0, -INT64_MAX},
      {"-9223372036854775808", ERANGE, 0},
      {"-99999999999999999999", ERANGE, 0},
      {"9223372036854775808", ERANGE, 0},
      {"18446744073709551615", ERANGE, 0},
      {"99999999999999999999", ERANGE, 0},
      {"1.0", EINVAL, 0},
      {"1e3", EINVAL, 0},
      {"\"1\"", EINVAL, 0},
      {"true", EINVAL, 0},
      {"null", EINVAL, 0},
      {"[1]", EINVAL, 0},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    json_object *root = NULL;
    char errbuf[256];
    CHECK_ZERO(json_parser_parse(cases[i].json, strlen(cases[i].json), &root,
                                 errbuf, sizeof(errbuf)));

    int64_t got = 0;
    EXPECT_EQ_INT(cases[i].want_status, json_parser_int64(root, &got));
    OK(got == cases[i].want);
    json_object_put(root);
  }

  return 0;
}

int main(void) {
  RUN_TEST(parse);
  RUN_TEST(parse_no_text);
  RUN_TEST(parse_depth);
  RUN_TEST(find);
  RUN_TEST(string);
  RUN_TEST(int64);

  END_TEST;
}
