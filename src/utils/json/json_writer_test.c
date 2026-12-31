/**
 * collectd - src/utils/json/json_writer_test.c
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
#include "utils/json/json_writer.h"

#define EXPECT_JSON(want, w)                                                   \
  do {                                                                         \
    char const *json = NULL;                                                   \
    CHECK_ZERO(json_writer_get(w, &json));                                     \
    EXPECT_EQ_STR(want, json);                                                 \
    EXPECT_EQ_INT((int)strlen(want), (int)json_writer_size(w));                \
  } while (0)

DEF_TEST(nesting) {
  json_writer_t *w;
  CHECK_NOT_NULL(w = json_writer_create());

  CHECK_ZERO(json_writer_object_open(w));
  CHECK_ZERO(json_writer_string(w, "empty object"));
  CHECK_ZERO(json_writer_object_open(w));
  CHECK_ZERO(json_writer_object_close(w));
  CHECK_ZERO(json_writer_string(w, "array"));
  CHECK_ZERO(json_writer_array_open(w));
  CHECK_ZERO(json_writer_array_open(w));
  CHECK_ZERO(json_writer_array_close(w));
  CHECK_ZERO(json_writer_bool(w, true));
  CHECK_ZERO(json_writer_bool(w, false));
  CHECK_ZERO(json_writer_null(w));
  CHECK_ZERO(json_writer_string(w, NULL));
  CHECK_ZERO(json_writer_object_open(w));
  CHECK_ZERO(json_writer_string(w, "key"));
  CHECK_ZERO(json_writer_string(w, "value"));
  CHECK_ZERO(json_writer_object_close(w));
  CHECK_ZERO(json_writer_array_close(w));
  CHECK_ZERO(json_writer_string(w, "last"));
  CHECK_ZERO(json_writer_int64(w, 1));
  CHECK_ZERO(json_writer_object_close(w));

  EXPECT_JSON("{\"empty object\":{},\"array\":[[],true,false,null,null,"
              "{\"key\":\"value\"}],\"last\":1}",
              w);

  json_writer_destroy(w);
  return 0;
}

DEF_TEST(string) {
  struct {
    char const *s;
    char const *want;
  } cases[] = {
      {"", "\"\""},
      {"plain", "\"plain\""},
      {"\"quoted\" \\ /", "\"\\\"quoted\\\" \\\\ /\""},
      {"\b\f\n\r\t", "\"\\b\\f\\n\\r\\t\""},
      {"\x01\x1f\x7f", "\"\\u0001\\u001F\x7f\""},
      {"gr\xc3\xbc\xc3\x9f", "\"gr\xc3\xbc\xc3\x9f\""},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    json_writer_t *w;
    CHECK_NOT_NULL(w = json_writer_create());
    CHECK_ZERO(json_writer_string(w, cases[i].s));
    EXPECT_JSON(cases[i].want, w);
    json_writer_destroy(w);
  }
  return 0;
}

DEF_TEST(numbers) {
  json_writer_t *w;
  CHECK_NOT_NULL(w = json_writer_create());

  CHECK_ZERO(json_writer_array_open(w));
  CHECK_ZERO(json_writer_int64(w, INT64_MIN));
  CHECK_ZERO(json_writer_int64(w, INT64_MAX));
  CHECK_ZERO(json_writer_uint64(w, UINT64_MAX));
  /* Whole numbers must remain recognizable as floating point numbers. */
  CHECK_ZERO(json_writer_double(w, 42));
  CHECK_ZERO(json_writer_double(w, -0.5));
  CHECK_ZERO(json_writer_double(w, 1e300));
  CHECK_ZERO(json_writer_array_close(w));

  EXPECT_JSON("[-9223372036854775808,9223372036854775807,18446744073709551615,"
              "42.0,-0.5,1.0000000000000000525e+300]",
              w);

  json_writer_destroy(w);
  return 0;
}

DEF_TEST(double_round_trip) {
  double cases[] = {0.1, 1.0 / 3.0, 3.14159265358979, 5e-324, 1.7e308};

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    json_writer_t *w;
    char const *json = NULL;
    CHECK_NOT_NULL(w = json_writer_create());
    CHECK_ZERO(json_writer_double(w, cases[i]));
    CHECK_ZERO(json_writer_get(w, &json));
    OK(strtod(json, NULL) == cases[i]);
    json_writer_destroy(w);
  }
  return 0;
}

DEF_TEST(errors) {
  json_writer_t *w;
  char const *json = NULL;
  CHECK_NOT_NULL(w = json_writer_create());

  /* empty and incomplete documents */
  EXPECT_EQ_INT(EINVAL, json_writer_get(w, &json));
  CHECK_ZERO(json_writer_array_open(w));
  EXPECT_EQ_INT(EINVAL, json_writer_get(w, &json));
  CHECK_ZERO(json_writer_array_close(w));
  CHECK_ZERO(json_writer_get(w, &json));

  /* only one value at the top level */
  EXPECT_EQ_INT(EINVAL, json_writer_null(w));

  /* errors are sticky */
  json_writer_reset(w);
  CHECK_ZERO(json_writer_array_open(w));
  EXPECT_EQ_INT(EDOM, json_writer_double(w, NAN));
  EXPECT_EQ_INT(EDOM, json_writer_int64(w, 1));
  EXPECT_EQ_INT(EDOM, json_writer_array_close(w));
  EXPECT_EQ_INT(EDOM, json_writer_get(w, &json));

  json_writer_reset(w);
  EXPECT_EQ_INT(EDOM, json_writer_double(w, INFINITY));

  /* object keys must be strings */
  json_writer_reset(w);
  CHECK_ZERO(json_writer_object_open(w));
  EXPECT_EQ_INT(EINVAL, json_writer_int64(w, 1));
  json_writer_reset(w);
  CHECK_ZERO(json_writer_object_open(w));
  EXPECT_EQ_INT(EINVAL, json_writer_string(w, NULL));

  /* missing value */
  json_writer_reset(w);
  CHECK_ZERO(json_writer_object_open(w));
  CHECK_ZERO(json_writer_string(w, "key"));
  EXPECT_EQ_INT(EINVAL, json_writer_object_close(w));

  /* mismatched brackets */
  json_writer_reset(w);
  CHECK_ZERO(json_writer_object_open(w));
  EXPECT_EQ_INT(EINVAL, json_writer_array_close(w));
  json_writer_reset(w);
  EXPECT_EQ_INT(EINVAL, json_writer_object_close(w));

  /* usable again after a reset */
  json_writer_reset(w);
  CHECK_ZERO(json_writer_null(w));
  EXPECT_JSON("null", w);

  json_writer_destroy(w);
  json_writer_destroy(NULL);
  return 0;
}

DEF_TEST(max_depth) {
  json_writer_t *w;
  CHECK_NOT_NULL(w = json_writer_create());

  int status = 0;
  for (int i = 0; i < JSON_WRITER_MAX_DEPTH; i++)
    status = status || json_writer_array_open(w);
  CHECK_ZERO(status);
  EXPECT_EQ_INT(ENOBUFS, json_writer_array_open(w));

  json_writer_destroy(w);
  return 0;
}

DEF_TEST(large_document) {
  json_writer_t *w;
  CHECK_NOT_NULL(w = json_writer_create());

  int status = json_writer_array_open(w);
  for (int i = 0; i < 100000; i++)
    status = status || json_writer_string(w, "0123456789");
  status = status || json_writer_array_close(w);
  CHECK_ZERO(status);

  char const *json = NULL;
  CHECK_ZERO(json_writer_get(w, &json));
  EXPECT_EQ_INT(100000 * 13 + 1, (int)strlen(json));
  EXPECT_EQ_INT((int)strlen(json), (int)json_writer_size(w));

  json_writer_destroy(w);
  return 0;
}

int main(void) {
  RUN_TEST(nesting);
  RUN_TEST(string);
  RUN_TEST(numbers);
  RUN_TEST(double_round_trip);
  RUN_TEST(errors);
  RUN_TEST(max_depth);
  RUN_TEST(large_document);

  END_TEST;
}
