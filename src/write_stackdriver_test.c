/**
 * collectd - src/write_stackdriver_test.c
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

#include "write_stackdriver.c" /* sic */

#include "testing.h"

DEF_TEST(parse_api_error) {
  struct {
    char const *body;
    char const *want;
  } cases[] = {
      {"{\"error\":{\"code\":400,\"message\":\"Bad request\",\"status\":"
       "\"INVALID_ARGUMENT\"}}",
       "API error 400: Bad request"},
      {" { \"error\" : { \"message\" : \"\\u00e4 \\\"\\n\", \"code\" : -1 } "
       "}\n",
       "API error -1: \xc3\xa4 \"\n"},
      {"{\"error\":{\"code\":400}}", "API error 400"},
      {"{\"error\":{\"message\":\"failed\"}}", "API error 0: failed"},
      {"{\"error\":{\"message\":\"\"}}", "API error 0: "},
      /* unexpected types */
      {"{\"error\":{\"code\":\"400\",\"message\":7}}", "API error 0"},
      {"{\"error\":{\"code\":4.5,\"message\":null}}", "API error 0"},
      {"{\"error\":{\"code\":1e2,\"message\":[\"x\"]}}", "API error 0"},
      {"{\"error\":[400,\"failed\"]}", "API error 0"},
      {"{\"error\":null}", "API error 0"},
      {"{}", "API error 0"},
      {"[]", "API error 0"},
      {"\"failed\"", "API error 0"},
      {"42", "API error 0"},
      /* no valid JSON */
      {NULL, "Unknown error (API error is NULL)"},
      {"", "Unknown error (API error is NULL)"},
      {"<html></html>", "Unknown error (API error is NULL)"},
      {"{\"error\":{\"code\":400", "Unknown error (API error is NULL)"},
      {"{\"error\":{\"code\":400}}}", "Unknown error (API error is NULL)"},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    api_error_t *err = parse_api_error(cases[i].body);
    EXPECT_EQ_STR(cases[i].want, API_ERROR_STRING(err));

    if (err != NULL)
      sfree(err->message);
    sfree(err);
  }

  return 0;
}

int main(void) {
  RUN_TEST(parse_api_error);

  END_TEST;
}
