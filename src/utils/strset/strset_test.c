/**
 * collectd - src/utils/strset/strset_test.c
 * Copyright (C) 2026       Florian octo Forster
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
#include "utils/strset/strset.h"

typedef struct {
  char const *strings[8];
  size_t num;
} collect_t;

static void collect_cb(char const *s, void *user_data) {
  collect_t *c = user_data;
  if (c->num < sizeof(c->strings) / sizeof(c->strings[0])) {
    c->strings[c->num] = s;
  }
  c->num++;
}

DEF_TEST(strset) {
  strset_t *set;
  CHECK_NOT_NULL(set = strset_create());
  EXPECT_EQ_UINT64(0, strset_size(set));
  EXPECT_EQ_INT(false, strset_contains(set, "foo"));

  EXPECT_EQ_INT(true, strset_add(set, "foo"));
  EXPECT_EQ_INT(true, strset_add(set, "bar"));
  EXPECT_EQ_INT(true, strset_add(set, "qux"));
  EXPECT_EQ_INT(false, strset_add(set, "foo"));
  EXPECT_EQ_UINT64(3, strset_size(set));

  EXPECT_EQ_INT(true, strset_contains(set, "foo"));
  EXPECT_EQ_INT(true, strset_contains(set, "bar"));
  EXPECT_EQ_INT(true, strset_contains(set, "qux"));
  EXPECT_EQ_INT(false, strset_contains(set, "baz"));

  collect_t got = {0};
  strset_foreach(set, collect_cb, &got);
  EXPECT_EQ_UINT64(3, got.num);
  EXPECT_EQ_STR("bar", got.strings[0]);
  EXPECT_EQ_STR("foo", got.strings[1]);
  EXPECT_EQ_STR("qux", got.strings[2]);

  EXPECT_EQ_INT(true, strset_remove(set, "foo"));
  EXPECT_EQ_INT(false, strset_remove(set, "foo"));
  EXPECT_EQ_INT(false, strset_contains(set, "foo"));
  EXPECT_EQ_UINT64(2, strset_size(set));

  got = (collect_t){0};
  strset_foreach(set, collect_cb, &got);
  EXPECT_EQ_UINT64(2, got.num);
  EXPECT_EQ_STR("bar", got.strings[0]);
  EXPECT_EQ_STR("qux", got.strings[1]);

  strset_reset(set);
  EXPECT_EQ_UINT64(0, strset_size(set));
  EXPECT_EQ_INT(false, strset_contains(set, "bar"));

  EXPECT_EQ_INT(true, strset_add(set, "bar"));
  EXPECT_EQ_INT(true, strset_remove(set, "bar"));
  EXPECT_EQ_UINT64(0, strset_size(set));

  strset_destroy(set);
  return 0;
}

int main(void) {
  RUN_TEST(strset);

  END_TEST;
}
