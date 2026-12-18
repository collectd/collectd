/**
 * collectd - src/utils/strbuf/strbuf_test.c
 * Copyright (C) 2020       Florian octo Forster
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
 *
 * Authors:
 *   Florian octo Forster <octo at collectd.org>
 */

#include "testing.h"
#include "utils/strbuf/strbuf.h"

#include <errno.h>
#include <stdbool.h>
#include <string.h>

#define STATIC_BUFFER_SIZE 9

int test_buffer(strbuf_t *buf, bool is_static) {
  CHECK_ZERO(strbuf_print(buf, "foo"));
  EXPECT_EQ_STR("foo", buf->ptr);

  CHECK_ZERO(strbuf_print(buf, "bar"));
  EXPECT_EQ_STR("foobar", buf->ptr);

  EXPECT_EQ_INT(is_static ? ENOSPC : 0, strbuf_printf(buf, "%d\n", 9000));
  char const *want = is_static ? "foobar90" : "foobar9000\n";
  EXPECT_EQ_STR(want, buf->ptr);

  if (is_static) {
    EXPECT_EQ_INT(ENOSPC, strbuf_print(buf, "buffer already filled"));
    EXPECT_EQ_STR("foobar90", buf->ptr);
  }

  strbuf_reset(buf);
  CHECK_ZERO(strlen(buf->ptr));

  EXPECT_EQ_INT(is_static ? ENOSPC : 0, strbuf_print(buf, "new content"));
  want = is_static ? "new cont" : "new content";
  EXPECT_EQ_STR(want, buf->ptr);

  strbuf_reset(buf);
  CHECK_ZERO(strlen(buf->ptr));

  CHECK_ZERO(strbuf_printn(buf, "foobar", 3));
  EXPECT_EQ_STR("foo", buf->ptr);

  if (is_static) {
    /* Exactly fills the buffer: not truncated. */
    CHECK_ZERO(strbuf_printn(buf, "barbazqux", 5));
    EXPECT_EQ_STR("foobarba", buf->ptr);

    strbuf_reset(buf);
    EXPECT_EQ_INT(ENOSPC, strbuf_printn(buf, "0123456789", 9));
    EXPECT_EQ_STR("01234567", buf->ptr);
  }

  return 0;
}

DEF_TEST(dynamic_heap) {
  strbuf_t *buf;
  CHECK_NOT_NULL(buf = strbuf_create());

  int status = test_buffer(buf, false);

  strbuf_destroy(buf);
  return status;
}

DEF_TEST(fixed_heap) {
  char mem[STATIC_BUFFER_SIZE];
  strbuf_t *buf;
  CHECK_NOT_NULL(buf = strbuf_create_fixed(mem, sizeof(mem)));

  int status = test_buffer(buf, true);

  strbuf_destroy(buf);
  return status;
}

DEF_TEST(dynamic_stack) {
  strbuf_t buf = {0};
  buf = STRBUF_CREATE;

  int status = test_buffer(&buf, false);

  STRBUF_DESTROY(buf);
  return status;
}

DEF_TEST(fixed_stack) {
  /* This somewhat unusual syntax ensures that `sizeof(b)` will return a wrong
   * number (size of the pointer, not the buffer; usually 4 or 8, depending on
   * architecture), failing the test. */
  char *b = (char[STATIC_BUFFER_SIZE]){0};
  size_t sz = STATIC_BUFFER_SIZE;
  strbuf_t buf = {0};
  buf = STRBUF_CREATE_FIXED(b, sz);

  int status = test_buffer(&buf, true);

  STRBUF_DESTROY(buf);
  return status;
}

DEF_TEST(static_stack) {
  char b[STATIC_BUFFER_SIZE];
  strbuf_t buf = {0};
  buf = STRBUF_CREATE_STATIC(b);

  int status = test_buffer(&buf, true);

  STRBUF_DESTROY(buf);
  return status;
}

DEF_TEST(print_escaped) {
  struct {
    char const *s;
    char const *need_escape;
    char escape_char;
    char const *want;
    int want_err;
  } cases[] = {
      {
          .s = "normal string",
          .need_escape = "\\\"\n\r\t",
          .escape_char = '\\',
          .want = "normal string",
      },
      {
          .s = "\"special\"\n",
          .need_escape = "\\\"\n\r\t",
          .escape_char = '\\',
          .want = "\\\"special\\\"\\n",
      },
      {
          /* string gets truncated */
          .s = "0123456789ABCDEF",
          .need_escape = ">",
          .escape_char = '<',
          .want = "0123456789ABCDE",
          .want_err = ENOSPC,
      },
      {
          /* string gets truncated */
          .s = "0123456789>BCDEF",
          .need_escape = ">",
          .escape_char = '<',
          .want = "0123456789<>BCD",
          .want_err = ENOSPC,
      },
      {
          /* truncation between escape_char and to-be-escaped char. */
          .s = "0123456789ABCD>F",
          .need_escape = ">",
          .escape_char = '<',
          .want = "0123456789ABCD",
          .want_err = ENOSPC,
      },
  };

  for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
    char mem[16] = {0};
    strbuf_t buf = STRBUF_CREATE_STATIC(mem);

    EXPECT_EQ_INT(cases[i].want_err,
                  strbuf_print_escaped(&buf, cases[i].s, cases[i].need_escape,
                                       cases[i].escape_char));
    EXPECT_EQ_STR(cases[i].want, buf.ptr);

    STRBUF_DESTROY(buf);
  }

  return 0;
}

DEF_TEST(print_restricted) {
  struct {
    char const *name;
    char const *s;
    char const *accept;
    char replace_char;
    char const *want;
    int want_err;
  } cases[] = {
      {
          .name = "no replacement",
          .s = "normal string",
          .accept = "abcdefghijklmnopqrstuvwxyz ",
          .replace_char = ' ',
          .want = "normal string",
      },
      {
          .name = "single replacement",
          .s = "normal string",
          .accept = "abcdefghijklmnopqrstuvwxyz_",
          .replace_char = '_',
          .want = "normal_string",
      },
      {
          .name = "double replacement",
          .s = "normal, string",
          .accept = "abcdefghijklmnopqrstuvwxyz_",
          .replace_char = '_',
          .want = "normal__string",
      },
      {
          .name = "empty string",
          .s = "",
          .accept = "abcdefghijklmnopqrstuvwxyz_",
          .replace_char = '_',
          .want = "",
      },
      {
          .name = "s is NULL",
          .s = NULL,
          .accept = "abcdefghijklmnopqrstuvwxyz_",
          .replace_char = '_',
          .want_err = EINVAL,
      },
      {
          .name = "accept is empty",
          .s = "normal string",
          .accept = "",
          .replace_char = '_',
          .want_err = EINVAL,
      },
      {
          .name = "accept is NULL",
          .s = "normal string",
          .accept = NULL,
          .replace_char = '_',
          .want_err = EINVAL,
      },
      {
          .name = "replace char is not in accept",
          .s = "normal string",
          .accept = "abcdefghijklmnopqrstuvwxyz_",
          .replace_char = '@',
          .want_err = EINVAL,
      },
      {
          .name = "replace char is zero",
          .s = "normal string",
          .accept = "abcdefghijklmnopqrstuvwxyz",
          .replace_char = 0,
          .want_err = EINVAL,
      },
  };

  for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
    printf("# Case %zu: %s\n", i, cases[i].name);
    strbuf_t buf = STRBUF_CREATE;

    EXPECT_EQ_INT(cases[i].want_err,
                  strbuf_print_restricted(&buf, cases[i].s, cases[i].accept,
                                          cases[i].replace_char));
    EXPECT_EQ_STR(cases[i].want, buf.ptr);
    if (cases[i].want_err == 0) {
      /* The string in buf has to have the same length as "s" and must entirely
       * consist of characters in "accept". */
      EXPECT_EQ_UINT64(strlen(cases[i].s), strspn(buf.ptr, cases[i].accept));
    }

    STRBUF_DESTROY(buf);
  }

  /* Truncated output is restricted, too. */
  char mem[8] = {0};
  strbuf_t buf = STRBUF_CREATE_STATIC(mem);
  EXPECT_EQ_INT(ENOSPC,
                strbuf_print_restricted(&buf, "a,b,c,d,e", "abcde_", '_'));
  EXPECT_EQ_STR("a_b_c_d", buf.ptr);

  return 0;
}

DEF_TEST(print_sanitized) {
  struct {
    char const *name;
    char const *s;
    char const *reject;
    char replace_char;
    char const *want;
    int want_err;
  } cases[] = {
      {
          .name = "nothing to replace",
          .s = "router78",
          .reject = "/:",
          .replace_char = '_',
          .want = "router78",
      },
      {
          .name = "replace rejected characters",
          .s = "a/b:c-d",
          .reject = "/:-",
          .replace_char = '_',
          .want = "a_b_c_d",
      },
      {
          .name = "only rejected characters",
          .s = "///",
          .reject = "/",
          .replace_char = '?',
          .want = "???",
      },
      {
          .name = "empty string",
          .s = "",
          .reject = "/",
          .replace_char = '_',
          .want = "",
      },
      {
          .name = "unrelated characters are not touched",
          /* \x0d, \x0f and \x1a used to be rejected by accident. */
          .s = "\x0d\x0f\x1a /:-.A",
          .reject = "/:-",
          .replace_char = '_',
          .want = "\x0d\x0f\x1a ___.A",
      },
      {
          .name = "non-ASCII characters",
          .s = "caf\xc3\xa9/\xff",
          .reject = "/",
          .replace_char = '_',
          .want = "caf\xc3\xa9_\xff",
      },
      {
          .name = "replace char is rejected",
          .s = "a/b",
          .reject = "/_",
          .replace_char = '_',
          .want_err = EINVAL,
      },
      {
          .name = "empty reject list",
          .s = "a/b",
          .reject = "",
          .replace_char = '_',
          .want_err = EINVAL,
      },
      {
          .name = "replace char is zero",
          .s = "a/b",
          .reject = "/",
          .replace_char = 0,
          .want_err = EINVAL,
      },
  };

  for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
    printf("# Case %zu: %s\n", i, cases[i].name);
    strbuf_t buf = STRBUF_CREATE;

    EXPECT_EQ_INT(cases[i].want_err,
                  strbuf_print_sanitized(&buf, cases[i].s, cases[i].reject,
                                         cases[i].replace_char));
    EXPECT_EQ_STR(cases[i].want, buf.ptr);
    if (cases[i].want_err == 0) {
      OK(strpbrk(buf.ptr, cases[i].reject) == NULL);
    }

    STRBUF_DESTROY(buf);
  }

  /* Existing content is not modified. */
  strbuf_t buf = STRBUF_CREATE;
  CHECK_ZERO(strbuf_print(&buf, "a/b:"));
  CHECK_ZERO(strbuf_print_sanitized(&buf, "c/d:", "/:", '_'));
  EXPECT_EQ_STR("a/b:c_d_", buf.ptr);
  STRBUF_DESTROY(buf);

  /* Truncated output is sanitized, too. */
  char mem[8] = {0};
  buf = STRBUF_CREATE_STATIC(mem);
  EXPECT_EQ_INT(ENOSPC, strbuf_print_sanitized(&buf, "a/b/c/d/e", "/", '_'));
  EXPECT_EQ_STR("a_b_c_d", buf.ptr);

  return 0;
}

int main(int argc, char **argv) /* {{{ */
{
  RUN_TEST(dynamic_heap);
  RUN_TEST(fixed_heap);
  RUN_TEST(dynamic_stack);
  RUN_TEST(fixed_stack);
  RUN_TEST(static_stack);
  RUN_TEST(print_escaped);
  RUN_TEST(print_restricted);
  RUN_TEST(print_sanitized);

  END_TEST;
} /* }}} int main */
