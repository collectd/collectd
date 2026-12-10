/**
 * collectd - src/buddyinfo_test.c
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

#include "buddyinfo.c" /* sic */
#include "testing.h"

#define TEST_PAGESIZE 4096

#define LABEL_NODE "system.memory.linux.numa.node"
#define LABEL_ZONE "system.memory.linux.zone"
#define LABEL_BLOCK_SIZE "system.memory.linux.buddy.block_size"

DEF_TEST(parse_line) {
  struct {
    char const *name;
    char const *line;
    int want_status;
    char const *want_node;
    char const *want_zone;
    size_t want_num;
    int64_t want_block_size[16];
    int64_t want_count[16];
  } cases[] = {
      {
          .name = "typical line with 11 orders",
          .line = "Node 0, zone   Normal    216     55    189    101     84  "
                  "   38     37     27      5      3    587\n",
          .want_node = "0",
          .want_zone = "Normal",
          .want_num = 11,
          .want_block_size = {4096, 8192, 16384, 32768, 65536, 131072, 262144,
                              524288, 1048576, 2097152, 4194304},
          .want_count = {216, 55, 189, 101, 84, 38, 37, 27, 5, 3, 587},
      },
      {
          .name = "number of orders is not hard-coded",
          .line = "Node 1, zone    DMA32 1 2 3 4 5 6 7 8 9 10 11 12 13 14\n",
          .want_node = "1",
          .want_zone = "DMA32",
          .want_num = 14,
          .want_block_size = {4096, 8192, 16384, 32768, 65536, 131072, 262144,
                              524288, 1048576, 2097152, 4194304, 8388608,
                              16777216, 33554432},
          .want_count = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14},
      },
      {
          .name = "non-numeric count is skipped",
          .line = "Node 0, zone      DMA      1      x      3\n",
          .want_node = "0",
          .want_zone = "DMA",
          .want_num = 2,
          .want_block_size = {4096, 16384},
          .want_count = {1, 3},
      },
      {
          .name = "empty line",
          .line = "\n",
      },
      {
          .name = "unrelated line",
          .line = "this is not a zone\n",
      },
      {
          .name = "too few fields",
          .line = "Node 0, zone\n",
          .want_status = EINVAL,
      },
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].name);

    metric_family_t fam = {
        .name = "test",
        .type = METRIC_TYPE_UP_DOWN,
    };

    /* buddyinfo_parse_line modifies its input. */
    char line[1024];
    sstrncpy(line, cases[i].line, sizeof(line));

    EXPECT_EQ_INT(cases[i].want_status,
                  buddyinfo_parse_line(line, TEST_PAGESIZE, NULL, &fam));
    EXPECT_EQ_UINT64(cases[i].want_num, fam.metric.num);

    for (size_t j = 0; j < cases[i].want_num; j++) {
      metric_t const *m = fam.metric.ptr + j;

      EXPECT_EQ_STR(cases[i].want_node, metric_label_get(m, LABEL_NODE));
      EXPECT_EQ_STR(cases[i].want_zone, metric_label_get(m, LABEL_ZONE));

      char want_block_size[32];
      ssnprintf(want_block_size, sizeof(want_block_size), "%" PRId64,
                cases[i].want_block_size[j]);
      EXPECT_EQ_STR(want_block_size, metric_label_get(m, LABEL_BLOCK_SIZE));

      EXPECT_EQ_UINT64(cases[i].want_count[j], m->value.up_down);
    }

    metric_family_metric_reset(&fam);
  }

  return 0;
}

DEF_TEST(parse_line_ignorelist) {
  /* Mirrors buddyinfo_config(): only the listed zones are collected. */
  ignorelist_t *il = ignorelist_create(1);
  CHECK_NOT_NULL(il);
  CHECK_ZERO(ignorelist_add(il, "DMA"));

  metric_family_t fam = {
      .name = "test",
      .type = METRIC_TYPE_UP_DOWN,
  };

  char normal[] = "Node 0, zone   Normal      1      2      3\n";
  EXPECT_EQ_INT(0, buddyinfo_parse_line(normal, TEST_PAGESIZE, il, &fam));
  EXPECT_EQ_UINT64(0, fam.metric.num);

  char dma[] = "Node 0, zone      DMA      1      2      3\n";
  EXPECT_EQ_INT(0, buddyinfo_parse_line(dma, TEST_PAGESIZE, il, &fam));
  EXPECT_EQ_UINT64(3, fam.metric.num);
  for (size_t i = 0; i < fam.metric.num; i++) {
    EXPECT_EQ_STR("DMA", metric_label_get(fam.metric.ptr + i, LABEL_ZONE));
  }

  metric_family_metric_reset(&fam);
  ignorelist_free(il);
  return 0;
}

int main(void) {
  RUN_TEST(parse_line);
  RUN_TEST(parse_line_ignorelist);

  END_TEST;
}
