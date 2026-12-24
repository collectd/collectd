/**
 * collectd - src/hugepages_test.c
 * Copyright (C) 2026      Florian octo Forster
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; only version 2 of the License is applicable.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin St, Fifth Floor, Boston, MA  02110-1301 USA
 *
 * Authors:
 *   Florian octo Forster <octo at collectd.org>
 **/

#include "hugepages.c" /* sic */
#include "testing.h"

DEF_TEST(append) {
  g_report_pages = g_report_bytes = g_report_utilization = true;

  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  hp_append(fams, "1", 2097152,
            (struct entry_info){.nr = 8, .surplus = 2, .free = 6});

  EXPECT_EQ_UINT64(1, fams[FAM_SURPLUS].metric.num);
  EXPECT_EQ_UINT64(2, fams[FAM_SURPLUS].metric.ptr[0].value.up_down);

  struct {
    char const *state;
    int64_t pages;
    int64_t bytes;
    double ratio;
  } want[] = {
      {"used", 2, 4194304, 0.25},
      {"free", 6, 12582912, 0.75},
  };

  size_t const state_fams[] = {FAM_USAGE, FAM_BYTES, FAM_UTILIZATION};
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(state_fams); i++) {
    metric_family_t const *fam = &fams[state_fams[i]];
    EXPECT_EQ_UINT64(STATIC_ARRAY_SIZE(want), fam->metric.num);

    for (size_t j = 0; j < STATIC_ARRAY_SIZE(want); j++) {
      metric_t const *m = fam->metric.ptr + j;
      EXPECT_EQ_STR("1", metric_label_get(m, label_node));
      EXPECT_EQ_STR("2097152", metric_label_get(m, label_page_size));
      EXPECT_EQ_STR(want[j].state, metric_label_get(m, label_state));
    }
  }

  for (size_t j = 0; j < STATIC_ARRAY_SIZE(want); j++) {
    EXPECT_EQ_UINT64(want[j].pages,
                     fams[FAM_USAGE].metric.ptr[j].value.up_down);
    EXPECT_EQ_UINT64(want[j].bytes,
                     fams[FAM_BYTES].metric.ptr[j].value.up_down);
    EXPECT_EQ_DOUBLE(want[j].ratio,
                     fams[FAM_UTILIZATION].metric.ptr[j].value.gauge);
  }

  for (size_t i = 0; i < FAM_MAX; i++) {
    metric_family_metric_reset(&fams[i]);
  }
  return 0;
}

DEF_TEST(append_empty_pool) {
  g_report_pages = g_report_utilization = true;

  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  hp_append(fams, NULL, 1073741824,
            (struct entry_info){.nr = 0, .surplus = 0, .free = 0});

  EXPECT_EQ_UINT64(2, fams[FAM_USAGE].metric.num);
  CHECK_ZERO(metric_label_get(fams[FAM_USAGE].metric.ptr, label_node) != NULL);
  /* No ratio without pages. */
  EXPECT_EQ_UINT64(0, fams[FAM_UTILIZATION].metric.num);

  for (size_t i = 0; i < FAM_MAX; i++) {
    metric_family_metric_reset(&fams[i]);
  }
  return 0;
}

int main(void) {
  RUN_TEST(append);
  RUN_TEST(append_empty_pool);

  END_TEST;
}
