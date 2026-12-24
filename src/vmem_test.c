/**
 * collectd - src/vmem_test.c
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

#include "testing.h"
#include "vmem.c" /* sic */

#define TEST_PAGESIZE 4096

static int check_label(metric_t const *m, char const *name, char const *want) {
  if (want == NULL) {
    OK(metric_label_get(m, name) == NULL);
  } else {
    EXPECT_EQ_STR(want, metric_label_get(m, name));
  }
  return 0;
}

DEF_TEST(parse_line) {
  struct {
    char const *line;
    bool verbose;
    int want_fam; /* FAM_MAX: nothing is appended. */
    uint64_t want_counter;
    double want_gauge;
    char const *want_item;
    char const *want_direction;
    char const *want_action;
    char const *want_page_type;
    char const *want_reclaimer;
    char const *want_zone;
    char const *want_flush_type;
  } cases[] = {
      {.line = "nr_dirty 3\n",
       .want_fam = FAM_USAGE,
       .want_gauge = 3 * TEST_PAGESIZE,
       .want_item = "dirty"},
      {.line = "nr_kernel_stack 16\n",
       .want_fam = FAM_USAGE,
       .want_gauge = 16 * 1024,
       .want_item = "kernel_stack"},
      {.line = "nr_anon_transparent_hugepages 5\n",
       .want_fam = FAM_HUGEPAGES,
       .want_gauge = 5,
       .want_item = "anon_transparent_hugepages"},
      {.line = "nr_dirtied 7\n",
       .want_fam = FAM_ACTIVITY,
       .want_counter = 7 * TEST_PAGESIZE,
       .want_action = "dirtied"},
      {.line = "nr_tlb_remote_flush 11\n",
       .want_fam = FAM_TLB_FLUSHES,
       .want_counter = 11,
       .want_flush_type = "remote_flush"},
      {.line = "pswpin 13\n",
       .want_fam = FAM_SWAP_OPS,
       .want_counter = 13,
       .want_direction = "in"},
      {.line = "pgpgout 17\n",
       .want_fam = FAM_PAGE_IO,
       .want_counter = 17 * 1024,
       .want_direction = "out"},
      {.line = "pgfree 19\n", .want_fam = FAM_MAX},
      {.line = "pgfree 19\n",
       .verbose = true,
       .want_fam = FAM_ACTIVITY,
       .want_counter = 19 * TEST_PAGESIZE,
       .want_action = "free"},
      {.line = "pgalloc_dma32 2\n",
       .verbose = true,
       .want_fam = FAM_ACTIVITY,
       .want_counter = 2 * TEST_PAGESIZE,
       .want_action = "alloc",
       .want_zone = "dma32"},
      {.line = "pgsteal_kswapd 2\n",
       .verbose = true,
       .want_fam = FAM_ACTIVITY,
       .want_counter = 2 * TEST_PAGESIZE,
       .want_action = "steal",
       .want_reclaimer = "kswapd"},
      {.line = "pgscan_direct_normal 2\n",
       .verbose = true,
       .want_fam = FAM_ACTIVITY,
       .want_counter = 2 * TEST_PAGESIZE,
       .want_action = "scan",
       .want_reclaimer = "direct",
       .want_zone = "normal"},
      {.line = "pgscan_file 2\n",
       .verbose = true,
       .want_fam = FAM_RECLAIM,
       .want_counter = 2 * TEST_PAGESIZE,
       .want_action = "scan",
       .want_page_type = "file"},
      {.line = "pgscan_direct_throttle 2\n",
       .verbose = true,
       .want_fam = FAM_MAX},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s", i, cases[i].line);

    metric_family_t fams[FAM_MAX];
    memcpy(fams, fams_template, sizeof(fams));
    vmem_faults_t faults = {0};
    verbose_output = cases[i].verbose;

    char line[64];
    sstrncpy(line, cases[i].line, sizeof(line));
    vmem_parse_line(fams, line, TEST_PAGESIZE, &faults);

    for (int f = 0; f < FAM_MAX; f++) {
      EXPECT_EQ_INT((f == cases[i].want_fam) ? 1 : 0, fams[f].metric.num);
    }
    if (cases[i].want_fam == FAM_MAX) {
      continue;
    }

    metric_family_t *fam = &fams[cases[i].want_fam];
    metric_t const *m = fam->metric.ptr;
    if (fam->type == METRIC_TYPE_GAUGE) {
      EXPECT_EQ_DOUBLE(cases[i].want_gauge, m->value.gauge);
    } else {
      EXPECT_EQ_UINT64(cases[i].want_counter, m->value.counter);
    }

    CHECK_ZERO(check_label(m, label_item, cases[i].want_item));
    CHECK_ZERO(check_label(m, label_direction, cases[i].want_direction));
    CHECK_ZERO(check_label(m, label_action, cases[i].want_action));
    CHECK_ZERO(check_label(m, label_page_type, cases[i].want_page_type));
    CHECK_ZERO(check_label(m, label_reclaimer, cases[i].want_reclaimer));
    CHECK_ZERO(check_label(m, label_zone, cases[i].want_zone));
    CHECK_ZERO(check_label(m, label_flush_type, cases[i].want_flush_type));

    metric_family_metric_reset(fam);
  }

  return 0;
}

DEF_TEST(append_faults) {
  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));
  vmem_faults_t faults = {0};

  char pgfault[] = "pgfault 100\n";
  vmem_parse_line(fams, pgfault, TEST_PAGESIZE, &faults);
  vmem_append_faults(fams, &faults);
  EXPECT_EQ_INT(0, fams[FAM_FAULTS].metric.num);

  char pgmajfault[] = "pgmajfault 30\n";
  vmem_parse_line(fams, pgmajfault, TEST_PAGESIZE, &faults);
  vmem_append_faults(fams, &faults);
  EXPECT_EQ_INT(2, fams[FAM_FAULTS].metric.num);

  for (size_t i = 0; i < fams[FAM_FAULTS].metric.num; i++) {
    metric_t const *m = fams[FAM_FAULTS].metric.ptr + i;
    char const *type = metric_label_get(m, label_fault_type);
    CHECK_NOT_NULL(type);
    EXPECT_EQ_UINT64((strcmp(type, "major") == 0) ? 30 : 70, m->value.counter);
  }

  metric_family_metric_reset(&fams[FAM_FAULTS]);
  return 0;
}

int main(void) {
  CHECK_ZERO(vmem_init());

  RUN_TEST(parse_line);
  RUN_TEST(append_faults);

  CHECK_ZERO(vmem_shutdown());
  END_TEST;
}
