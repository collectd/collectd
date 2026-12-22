/**
 * collectd - src/iptables_test.c
 * MIT License
 *
 * Copyright (C) 2026       Florian octo Forster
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

#include "iptables.c"
#include "testing.h"

/* A rule with a single "comment" match, laid out as returned by libiptc. */
#define MATCH_SIZE XT_ALIGN(sizeof(struct xt_entry_match) + 256)

static void init_match(struct xt_entry_match *match, char const *comment) {
  match->u.user.match_size = MATCH_SIZE;
  sstrncpy(match->u.user.name, "comment", sizeof(match->u.user.name));
  sstrncpy((char *)match->data, comment, 256);
}

DEF_TEST(submit_match) {
  struct {
    char const *title;
    int rule_type;
    char *comment;
    int num;
    char *name;
    /* Expected labels; the rule is not selected if both are NULL. */
    char const *want_comment;
    char const *want_number;
  } cases[] = {
      {"all comments", RTYPE_COMMENT_ALL, NULL, 0, NULL, "ssh", NULL},
      {"matching comment", RTYPE_COMMENT, "ssh", 0, NULL, "ssh", NULL},
      {"other comment", RTYPE_COMMENT, "http", 0, NULL, NULL, NULL},
      {"matching number", RTYPE_NUM, NULL, 3, NULL, NULL, "3"},
      {"other number", RTYPE_NUM, NULL, 4, NULL, NULL, NULL},
      {"name and comment", RTYPE_COMMENT, "ssh", 0, "admin", "ssh", NULL},
      {"name and number", RTYPE_NUM, NULL, 3, "admin", NULL, "3"},
  };

  union {
    struct ipt_entry entry;
    char buffer[sizeof(struct ipt_entry) + MATCH_SIZE];
  } rule = {0};
  rule.entry.target_offset = sizeof(rule);
  rule.entry.counters.bcnt = 1234;
  rule.entry.counters.pcnt = 56;
  struct xt_entry_match *match = (void *)rule.entry.elems;
  init_match(match, "ssh");

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].title);

    ip_chain_t chain = {
        .ip_version = IPV4,
        .table = "filter",
        .chain = "INPUT",
        .rule_type = cases[i].rule_type,
        .name = cases[i].name,
    };
    if (cases[i].rule_type == RTYPE_NUM)
      chain.rule.num = cases[i].num;
    else
      chain.rule.comment = cases[i].comment;

    metric_family_t fams[FAM_MAX];
    memcpy(fams, fams_template, sizeof(fams));

    if (chain.rule_type == RTYPE_NUM)
      submit_match(NULL, &rule.entry, &chain, 3, fams);
    else
      IPT_MATCH_ITERATE(&rule.entry, submit_match, &rule.entry, &chain, 3,
                        fams);

    size_t want_num = (cases[i].want_comment || cases[i].want_number) ? 1 : 0;
    EXPECT_EQ_INT(want_num, fams[FAM_IO].metric.num);
    EXPECT_EQ_INT(want_num, fams[FAM_PACKETS].metric.num);

    for (size_t f = 0; want_num && (f < FAM_MAX); f++) {
      metric_t const *m = fams[f].metric.ptr;
      EXPECT_EQ_STR("ipv4", metric_label_get(m, "network.type"));
      EXPECT_EQ_STR("filter", metric_label_get(m, "iptables.table"));
      EXPECT_EQ_STR("INPUT", metric_label_get(m, "iptables.chain"));
      EXPECT_EQ_STR(cases[i].want_comment,
                    metric_label_get(m, "iptables.rule.comment"));
      EXPECT_EQ_STR(cases[i].want_number,
                    metric_label_get(m, "iptables.rule.number"));
      EXPECT_EQ_STR(cases[i].name, metric_label_get(m, "iptables.rule.name"));
      EXPECT_EQ_UINT64((f == FAM_IO) ? 1234 : 56, m->value.counter);
    }

    for (size_t f = 0; f < FAM_MAX; f++)
      metric_family_metric_reset(&fams[f]);
  }

  return 0;
}

DEF_TEST(submit6_match) {
  union {
    struct ip6t_entry entry;
    char buffer[sizeof(struct ip6t_entry) + MATCH_SIZE];
  } rule = {0};
  rule.entry.target_offset = sizeof(rule);
  rule.entry.counters.bcnt = 4321;
  rule.entry.counters.pcnt = 65;
  struct xt_entry_match *match = (void *)rule.entry.elems;
  init_match(match, "dns");

  ip_chain_t chain = {
      .ip_version = IPV6,
      .table = "mangle",
      .chain = "OUTPUT",
      .rule_type = RTYPE_COMMENT_ALL,
  };

  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  IP6T_MATCH_ITERATE(&rule.entry, submit6_match, &rule.entry, &chain, 1, fams);

  EXPECT_EQ_INT(1, fams[FAM_IO].metric.num);
  metric_t const *m = fams[FAM_IO].metric.ptr;
  EXPECT_EQ_STR("ipv6", metric_label_get(m, "network.type"));
  EXPECT_EQ_STR("mangle", metric_label_get(m, "iptables.table"));
  EXPECT_EQ_STR("OUTPUT", metric_label_get(m, "iptables.chain"));
  EXPECT_EQ_STR("dns", metric_label_get(m, "iptables.rule.comment"));
  EXPECT_EQ_UINT64(4321, m->value.counter);

  EXPECT_EQ_INT(1, fams[FAM_PACKETS].metric.num);
  EXPECT_EQ_UINT64(65, fams[FAM_PACKETS].metric.ptr[0].value.counter);

  for (size_t f = 0; f < FAM_MAX; f++)
    metric_family_metric_reset(&fams[f]);

  return 0;
}

#define STRING_VALUE(s)                                                        \
  { .value.string = (s), .type = OCONFIG_TYPE_STRING }
#define NUMBER_VALUE(n)                                                        \
  { .value.number = (n), .type = OCONFIG_TYPE_NUMBER }

DEF_TEST(config) {
  oconfig_value_t chain_args[] = {STRING_VALUE("filter"),
                                  STRING_VALUE("INPUT")};
  oconfig_value_t name = STRING_VALUE("named.rule");
  oconfig_value_t three = NUMBER_VALUE(3);
  oconfig_value_t zero = NUMBER_VALUE(0);
  /* A comment which looks like a number stays a comment. */
  oconfig_value_t comment = STRING_VALUE("0");

  oconfig_item_t number_opt = {
      .key = "Number", .values = &three, .values_num = 1};
  oconfig_item_t comment_opt = {
      .key = "Comment", .values = &comment, .values_num = 1};

  oconfig_item_t rules[] = {
      {.key = "Rule",
       .values = &name,
       .values_num = 1,
       .children = &number_opt,
       .children_num = 1},
      {.key = "Rule", .children = &comment_opt, .children_num = 1},
  };
  oconfig_item_t chains[] = {
      {.key = "Chain",
       .values = chain_args,
       .values_num = 2,
       .children = rules,
       .children_num = STATIC_ARRAY_SIZE(rules)},
      {.key = "Chain6", .values = chain_args, .values_num = 2},
  };
  oconfig_item_t root = {.children = chains,
                         .children_num = STATIC_ARRAY_SIZE(chains)};

  CHECK_ZERO(iptables_config(&root));
  EXPECT_EQ_INT(3, chain_num);

  EXPECT_EQ_INT(IPV4, chain_list[0]->ip_version);
  EXPECT_EQ_STR("filter", chain_list[0]->table);
  EXPECT_EQ_STR("INPUT", chain_list[0]->chain);
  EXPECT_EQ_INT(RTYPE_NUM, chain_list[0]->rule_type);
  EXPECT_EQ_INT(3, chain_list[0]->rule.num);
  EXPECT_EQ_STR("named.rule", chain_list[0]->name);

  EXPECT_EQ_INT(RTYPE_COMMENT, chain_list[1]->rule_type);
  EXPECT_EQ_STR("0", chain_list[1]->rule.comment);
  EXPECT_EQ_PTR(NULL, chain_list[1]->name);

  EXPECT_EQ_INT(IPV6, chain_list[2]->ip_version);
  EXPECT_EQ_INT(RTYPE_COMMENT_ALL, chain_list[2]->rule_type);

  CHECK_ZERO(iptables_shutdown());
  chain_num = 0;

  /* Invalid <Rule> blocks */
  oconfig_item_t both[] = {number_opt, comment_opt};
  oconfig_item_t zero_opt = {.key = "Number", .values = &zero, .values_num = 1};
  oconfig_item_t string_number = {
      .key = "Number", .values = &comment, .values_num = 1};
  oconfig_item_t unknown = {
      .key = "Position", .values = &three, .values_num = 1};
  struct {
    oconfig_item_t *children;
    int children_num;
  } invalid[] = {
      {NULL, 0}, {both, 2}, {&zero_opt, 1}, {&string_number, 1}, {&unknown, 1},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(invalid); i++) {
    printf("## Invalid rule %zu\n", i);
    oconfig_item_t rule = {.key = "Rule",
                           .children = invalid[i].children,
                           .children_num = invalid[i].children_num};
    ip_chain_t cfg = {0};
    EXPECT_EQ_INT(1, iptables_config_rule(&rule, &cfg) != 0);
    iptables_chain_reset(&cfg);
  }

  /* The old one-line syntax is rejected. */
  oconfig_value_t old_args[] = {STRING_VALUE("filter"), STRING_VALUE("INPUT"),
                                NUMBER_VALUE(3)};
  oconfig_item_t old = {.key = "Chain", .values = old_args, .values_num = 3};
  EXPECT_EQ_INT(EINVAL, iptables_config_chain(IPV4, &old));
  EXPECT_EQ_INT(0, chain_num);

  return 0;
}

DEF_TEST(invalid_comment) {
  union {
    struct ipt_entry entry;
    char buffer[sizeof(struct ipt_entry) + MATCH_SIZE];
  } rule = {0};
  rule.entry.target_offset = sizeof(rule);
  struct xt_entry_match *match = (void *)rule.entry.elems;
  init_match(match, "latin1 \xe4");

  ip_chain_t chain = {
      .ip_version = IPV4,
      .table = "filter",
      .chain = "INPUT",
      .rule_type = RTYPE_COMMENT_ALL,
  };

  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  EXPECT_EQ_INT(0, submit_match(match, &rule.entry, &chain, 1, fams));
  EXPECT_EQ_INT(0, fams[FAM_IO].metric.num);
  EXPECT_EQ_INT(0, fams[FAM_PACKETS].metric.num);

  return 0;
}

int main(void) {
  RUN_TEST(config);
  RUN_TEST(submit_match);
  RUN_TEST(submit6_match);
  RUN_TEST(invalid_comment);

  END_TEST;
}
