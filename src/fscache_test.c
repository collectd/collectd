/**
 * collectd - src/fscache_test.c
 * Copyright (C) 2026       Florian "octo" Forster
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 *
 * Authors:
 *   Florian "octo" Forster <octo@collectd.org>
 **/

#include "fscache.c" /* sic */
#include "testing.h"

DEF_TEST(parse_line) {
  struct {
    char const *line;
    int family;
    size_t num;
    size_t index;
    char const *label_name;
    char const *label_value;
    int64_t value;
  } cases[] = {
      {"FS-Cache statistics\n", FAM_EVENTS, 0},
      {"Allocs : n=3 ok=2\n", FAM_EVENTS, 2, 1, section_label, "Allocs", 2},
      {"Allocs : n=3 ok=2\n", FAM_EVENTS, 2, 1, event_label, "ok", 2},
      {"Cookies: idx=2 dat=5\n", FAM_EVENTS, 2, 0, event_label, "idx", 2},
      {"Cookies: n=7 v=1 vcol=0\n", FAM_COOKIES, 1, 0, NULL, NULL, 7},
      {"Cookies: n=7 v=1 vcol=0\n", FAM_VOLUMES, 1, 0, NULL, NULL, 1},
      {"Cookies: n=7 v=1 vcol=0\n", FAM_EVENTS, 1, 0, event_label, "vcol", 0},
      {"LRU    : n=4 exp=9 at=250\n", FAM_COOKIES_LRU, 1, 0, NULL, NULL, 4},
      {"LRU    : n=4 exp=9 at=250\n", FAM_EVENTS, 1, 0, event_label, "exp", 9},
      {"CacheOp: alo=1 luo=2\n", FAM_OPERATIONS, 2, 1, operation_label, "luo",
       2},
      {"RdHelp : RA=8 rr=2 sr=3\n", FAM_REQUESTS, 2, 1, request_label,
       "subrequest", 3},
      {"Objs   : rr=1 sr=2 bq=6 bqs=4,4 wsc=0\n", FAM_BVECQ, 1, 0, NULL, NULL,
       6},
      {"Objs   : rr=1 sr=2 bq=6 bqs=4,4 wsc=0\n", FAM_EVENTS, 1, 0, event_label,
       "wsc", 0},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s", i, cases[i].line);

    metric_family_t fams[FAM_MAX];
    memcpy(fams, fams_template, sizeof(fams));

    char line[BUFSIZE];
    sstrncpy(line, cases[i].line, sizeof(line));
    fscache_parse_line(fams, line);

    metric_family_t *fam = &fams[cases[i].family];
    EXPECT_EQ_UINT64(cases[i].num, fam->metric.num);
    if (cases[i].num > 0) {
      metric_t const *m = &fam->metric.ptr[cases[i].index];
      if (cases[i].label_name != NULL)
        EXPECT_EQ_STR(cases[i].label_value,
                      metric_label_get(m, cases[i].label_name));

      int64_t got = (fam->type == METRIC_TYPE_COUNTER)
                        ? (int64_t)m->value.counter
                        : m->value.up_down;
      EXPECT_EQ_INT(cases[i].value, got);
    }

    for (size_t j = 0; j < FAM_MAX; j++)
      metric_family_metric_reset(&fams[j]);
  }

  return 0;
}

int main(void) {
  RUN_TEST(parse_line);

  END_TEST;
}
