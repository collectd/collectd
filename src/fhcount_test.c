/**
 * collectd - src/fhcount_test.c
 * Copyright (C) 2026      Florian octo Forster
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
 *   Florian octo Forster <octo at collectd.org>
 **/

#include "fhcount.c" /* sic */
#include "testing.h"

static void reset(metric_family_t *fams) {
  for (size_t i = 0; i < FAM_MAX; i++) {
    metric_family_metric_reset(&fams[i]);
  }
}

DEF_TEST(parse) {
  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  char line[] = "2000\t500\t10000\n";
  CHECK_ZERO(fhcount_parse(line, true, true, fams));

  EXPECT_EQ_INT(2, fams[FAM_USAGE].metric.num);
  metric_t const *m = fams[FAM_USAGE].metric.ptr;
  EXPECT_EQ_STR("used", metric_label_get(&m[0], "system.file_handle.state"));
  EXPECT_EQ_INT(2000, m[0].value.up_down);
  EXPECT_EQ_STR("unused", metric_label_get(&m[1], "system.file_handle.state"));
  EXPECT_EQ_INT(500, m[1].value.up_down);

  EXPECT_EQ_INT(1, fams[FAM_LIMIT].metric.num);
  EXPECT_EQ_INT(10000, fams[FAM_LIMIT].metric.ptr[0].value.up_down);

  EXPECT_EQ_INT(2, fams[FAM_UTILIZATION].metric.num);
  m = fams[FAM_UTILIZATION].metric.ptr;
  EXPECT_EQ_STR("used", metric_label_get(&m[0], "system.file_handle.state"));
  EXPECT_EQ_DOUBLE(0.2, m[0].value.gauge);
  EXPECT_EQ_STR("unused", metric_label_get(&m[1], "system.file_handle.state"));
  EXPECT_EQ_DOUBLE(0.05, m[1].value.gauge);

  reset(fams);
  return 0;
}

DEF_TEST(parse_options) {
  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  char line_absolute[] = "2000 0 10000\n";
  CHECK_ZERO(fhcount_parse(line_absolute, true, false, fams));
  EXPECT_EQ_INT(2, fams[FAM_USAGE].metric.num);
  EXPECT_EQ_INT(1, fams[FAM_LIMIT].metric.num);
  EXPECT_EQ_INT(0, fams[FAM_UTILIZATION].metric.num);
  reset(fams);

  char line_percentage[] = "2000 0 10000\n";
  CHECK_ZERO(fhcount_parse(line_percentage, false, true, fams));
  EXPECT_EQ_INT(0, fams[FAM_USAGE].metric.num);
  EXPECT_EQ_INT(0, fams[FAM_LIMIT].metric.num);
  EXPECT_EQ_INT(2, fams[FAM_UTILIZATION].metric.num);
  reset(fams);

  return 0;
}

DEF_TEST(parse_invalid) {
  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  char line[] = "2000 0\n";
  EXPECT_EQ_INT(EINVAL, fhcount_parse(line, true, true, fams));
  for (size_t i = 0; i < FAM_MAX; i++) {
    EXPECT_EQ_INT(0, fams[i].metric.num);
  }

  return 0;
}

int main(void) {
  RUN_TEST(parse);
  RUN_TEST(parse_options);
  RUN_TEST(parse_invalid);

  END_TEST;
}
