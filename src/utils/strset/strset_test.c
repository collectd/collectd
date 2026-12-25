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
#include "utils/common/common.h"
#include "utils/strset/strset.h"

#include <errno.h>

typedef struct {
  char const *strings[8];
  size_t num;
} collect_t;

static int collect_cb(char const *s, void *user_data) {
  collect_t *c = user_data;
  if (c->num < sizeof(c->strings) / sizeof(c->strings[0])) {
    c->strings[c->num] = s;
  }
  c->num++;
  return 0;
}

/* stop_at_cb collects strings until it sees "stop_at", then returns "status".
 */
typedef struct {
  collect_t collect;
  char const *stop_at;
  int status;
} stop_at_t;

static int stop_at_cb(char const *s, void *user_data) {
  stop_at_t *sa = user_data;
  collect_cb(s, &sa->collect);
  if (strcmp(s, sa->stop_at) == 0) {
    return sa->status;
  }
  return 0;
}

DEF_TEST(strset) {
  strset_t *set;
  CHECK_NOT_NULL(set = strset_create());
  EXPECT_EQ_UINT64(0, strset_size(set));
  EXPECT_EQ_INT(false, strset_contains(set, "foo"));

  CHECK_ZERO(strset_add(set, "foo"));
  CHECK_ZERO(strset_add(set, "bar"));
  CHECK_ZERO(strset_add(set, "qux"));
  EXPECT_EQ_INT(EEXIST, strset_add(set, "foo"));
  EXPECT_EQ_INT(EINVAL, strset_add(set, NULL));
  EXPECT_EQ_INT(EINVAL, strset_add(NULL, "foo"));
  EXPECT_EQ_UINT64(3, strset_size(set));

  EXPECT_EQ_INT(true, strset_contains(set, "foo"));
  EXPECT_EQ_INT(true, strset_contains(set, "bar"));
  EXPECT_EQ_INT(true, strset_contains(set, "qux"));
  EXPECT_EQ_INT(false, strset_contains(set, "baz"));

  collect_t got = {0};
  EXPECT_EQ_INT(0, strset_foreach(set, collect_cb, &got));
  EXPECT_EQ_UINT64(3, got.num);
  EXPECT_EQ_STR("bar", got.strings[0]);
  EXPECT_EQ_STR("foo", got.strings[1]);
  EXPECT_EQ_STR("qux", got.strings[2]);

  EXPECT_EQ_INT(true, strset_remove(set, "foo"));
  EXPECT_EQ_INT(false, strset_remove(set, "foo"));
  EXPECT_EQ_INT(false, strset_contains(set, "foo"));
  EXPECT_EQ_UINT64(2, strset_size(set));

  got = (collect_t){0};
  EXPECT_EQ_INT(0, strset_foreach(set, collect_cb, &got));
  EXPECT_EQ_UINT64(2, got.num);
  EXPECT_EQ_STR("bar", got.strings[0]);
  EXPECT_EQ_STR("qux", got.strings[1]);

  strset_reset(set);
  EXPECT_EQ_UINT64(0, strset_size(set));
  EXPECT_EQ_INT(false, strset_contains(set, "bar"));

  CHECK_ZERO(strset_add(set, "bar"));
  EXPECT_EQ_INT(true, strset_remove(set, "bar"));
  EXPECT_EQ_UINT64(0, strset_size(set));

  strset_destroy(set);
  return 0;
}

DEF_TEST(foreach_stop) {
  strset_t *set;
  CHECK_NOT_NULL(set = strset_create());
  CHECK_ZERO(strset_add(set, "a"));
  CHECK_ZERO(strset_add(set, "b"));
  CHECK_ZERO(strset_add(set, "c"));

  /* STRSET_STOP stops the iteration and strset_foreach reports success. */
  stop_at_t sa = {.stop_at = "b", .status = STRSET_STOP};
  EXPECT_EQ_INT(0, strset_foreach(set, stop_at_cb, &sa));
  EXPECT_EQ_UINT64(2, sa.collect.num);

  /* Any other value stops the iteration and is returned. */
  sa = (stop_at_t){.stop_at = "a", .status = EIO};
  EXPECT_EQ_INT(EIO, strset_foreach(set, stop_at_cb, &sa));
  EXPECT_EQ_UINT64(1, sa.collect.num);

  sa = (stop_at_t){.stop_at = "c", .status = -1};
  EXPECT_EQ_INT(-1, strset_foreach(set, stop_at_cb, &sa));
  EXPECT_EQ_UINT64(3, sa.collect.num);

  EXPECT_EQ_INT(EINVAL, strset_foreach(set, NULL, NULL));

  collect_t got = {0};
  EXPECT_EQ_INT(0, strset_foreach(NULL, collect_cb, &got));
  EXPECT_EQ_UINT64(0, got.num);

  strset_destroy(set);
  return 0;
}

DEF_TEST(add_array) {
  strset_t *set;
  CHECK_NOT_NULL(set = strset_create());

  char const *const initial[] = {"alpha", "beta", "gamma"};
  CHECK_ZERO(strset_add_array(set, initial, STATIC_ARRAY_SIZE(initial)));
  EXPECT_EQ_UINT64(3, strset_size(set));
  EXPECT_EQ_INT(true, strset_contains(set, "alpha"));
  EXPECT_EQ_INT(true, strset_contains(set, "beta"));
  EXPECT_EQ_INT(true, strset_contains(set, "gamma"));

  /* Duplicate entries (already in the set or duplicated within the array)
   * must be ignored and return 0. */
  char const *const overlaps[] = {"beta", "delta", "beta", "gamma"};
  CHECK_ZERO(strset_add_array(set, overlaps, STATIC_ARRAY_SIZE(overlaps)));
  EXPECT_EQ_UINT64(4, strset_size(set));
  EXPECT_EQ_INT(true, strset_contains(set, "delta"));

  /* Empty array is a no-op and succeeds. */
  CHECK_ZERO(strset_add_array(set, NULL, 0));
  EXPECT_EQ_UINT64(4, strset_size(set));

  /* Invalid arguments return EINVAL. */
  EXPECT_EQ_INT(EINVAL,
                strset_add_array(NULL, initial, STATIC_ARRAY_SIZE(initial)));
  EXPECT_EQ_INT(EINVAL, strset_add_array(set, NULL, 1));

  strset_destroy(set);
  return 0;
}

int main(void) {
  RUN_TEST(strset);
  RUN_TEST(foreach_stop);
  RUN_TEST(add_array);

  END_TEST;
}
