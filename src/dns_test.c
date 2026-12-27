/**
 * collectd - src/dns_test.c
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

#include "dns.c" /* sic */
#include "testing.h"

#define LABEL_DIRECTION "dns.traffic.direction"
#define LABEL_QTYPE "dns.question.type"
#define LABEL_OPCODE "dns.opcode"
#define LABEL_RCODE "dns.response.code"

static void counter_list_reset(counter_list_t **list) {
  while (*list != NULL) {
    counter_list_t *entry = (*list)->next;
    free(*list);
    *list = entry;
  }
}

DEF_TEST(read_internal) {
  struct {
    char const *name;
    counter_t tr_queries;
    counter_t tr_responses;
    size_t qtypes;
    unsigned int qtype_keys[4];
    unsigned int qtype_values[4];
    size_t opcodes;
    unsigned int opcode_keys[4];
    unsigned int opcode_values[4];
    size_t rcodes;
    unsigned int rcode_keys[4];
    unsigned int rcode_values[4];
    size_t want_traffic;
  } cases[] = {
      {
          .name = "no traffic and empty lists produce no metrics",
          .want_traffic = 0,
      },
      {
          .name = "query traffic only still reports both directions",
          .tr_queries = 100,
          .want_traffic = 2,
      },
      {
          .name = "counters are reported by question type, opcode, and "
                  "response code",
          .tr_queries = 1000,
          .tr_responses = 2000,
          .qtypes = 3,
          .qtype_keys = {1, 28, 300},
          .qtype_values = {10, 20, 3},
          .opcodes = 2,
          .opcode_keys = {0, 4},
          .opcode_values = {5, 7},
          .rcodes = 2,
          .rcode_keys = {3, 0},
          .rcode_values = {2, 9},
          .want_traffic = 2,
      },
  };

  /* The family definitions are the plugin's public interface. */
  EXPECT_EQ_STR("dns.traffic", fams_template[FAM_TRAFFIC].name);
  EXPECT_EQ_STR("By", fams_template[FAM_TRAFFIC].unit);
  EXPECT_EQ_INT(METRIC_TYPE_COUNTER, fams_template[FAM_TRAFFIC].type);
  EXPECT_EQ_STR("dns.queries", fams_template[FAM_QUERIES].name);
  EXPECT_EQ_STR("{query}", fams_template[FAM_QUERIES].unit);
  EXPECT_EQ_INT(METRIC_TYPE_COUNTER, fams_template[FAM_QUERIES].type);
  EXPECT_EQ_STR("dns.messages", fams_template[FAM_MESSAGES].name);
  EXPECT_EQ_STR("{message}", fams_template[FAM_MESSAGES].unit);
  EXPECT_EQ_INT(METRIC_TYPE_COUNTER, fams_template[FAM_MESSAGES].type);
  EXPECT_EQ_STR("dns.responses", fams_template[FAM_RESPONSES].name);
  EXPECT_EQ_STR("{response}", fams_template[FAM_RESPONSES].unit);
  EXPECT_EQ_INT(METRIC_TYPE_COUNTER, fams_template[FAM_RESPONSES].type);

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].name);

    counter_list_reset(&qtype_list);
    counter_list_reset(&opcode_list);
    counter_list_reset(&rcode_list);

    tr_queries = cases[i].tr_queries;
    tr_responses = cases[i].tr_responses;
    for (size_t j = 0; j < cases[i].qtypes; j++) {
      counter_list_add(&qtype_list, cases[i].qtype_keys[j],
                       cases[i].qtype_values[j]);
    }
    for (size_t j = 0; j < cases[i].opcodes; j++) {
      counter_list_add(&opcode_list, cases[i].opcode_keys[j],
                       cases[i].opcode_values[j]);
    }
    for (size_t j = 0; j < cases[i].rcodes; j++) {
      counter_list_add(&rcode_list, cases[i].rcode_keys[j],
                       cases[i].rcode_values[j]);
    }

    metric_family_t fams[FAM_MAX];
    memcpy(fams, fams_template, sizeof(fams));
    dns_read_internal(fams);

    EXPECT_EQ_UINT64(cases[i].want_traffic, fams[FAM_TRAFFIC].metric.num);
    if (cases[i].want_traffic == 2) {
      metric_t const *m = fams[FAM_TRAFFIC].metric.ptr;
      EXPECT_EQ_STR("query", metric_label_get(m, LABEL_DIRECTION));
      EXPECT_EQ_UINT64(cases[i].tr_queries, m->value.counter);

      m = fams[FAM_TRAFFIC].metric.ptr + 1;
      EXPECT_EQ_STR("response", metric_label_get(m, LABEL_DIRECTION));
      EXPECT_EQ_UINT64(cases[i].tr_responses, m->value.counter);
    }

    EXPECT_EQ_UINT64(cases[i].qtypes, fams[FAM_QUERIES].metric.num);
    for (size_t j = 0; j < cases[i].qtypes; j++) {
      metric_t const *m = fams[FAM_QUERIES].metric.ptr + j;
      EXPECT_EQ_STR(qtype_str((int)cases[i].qtype_keys[j]),
                    metric_label_get(m, LABEL_QTYPE));
      EXPECT_EQ_UINT64(cases[i].qtype_values[j], m->value.counter);
    }

    EXPECT_EQ_UINT64(cases[i].opcodes, fams[FAM_MESSAGES].metric.num);
    for (size_t j = 0; j < cases[i].opcodes; j++) {
      metric_t const *m = fams[FAM_MESSAGES].metric.ptr + j;
      EXPECT_EQ_STR(opcode_str((int)cases[i].opcode_keys[j]),
                    metric_label_get(m, LABEL_OPCODE));
      EXPECT_EQ_UINT64(cases[i].opcode_values[j], m->value.counter);
    }

    EXPECT_EQ_UINT64(cases[i].rcodes, fams[FAM_RESPONSES].metric.num);
    for (size_t j = 0; j < cases[i].rcodes; j++) {
      metric_t const *m = fams[FAM_RESPONSES].metric.ptr + j;
      EXPECT_EQ_STR(rcode_str((int)cases[i].rcode_keys[j]),
                    metric_label_get(m, LABEL_RCODE));
      EXPECT_EQ_UINT64(cases[i].rcode_values[j], m->value.counter);
    }

    for (size_t j = 0; j < FAM_MAX; j++) {
      metric_family_metric_reset(&fams[j]);
    }
  }

  counter_list_reset(&qtype_list);
  counter_list_reset(&opcode_list);
  counter_list_reset(&rcode_list);

  return 0;
}

int main(void) {
  RUN_TEST(read_internal);

  END_TEST;
}
