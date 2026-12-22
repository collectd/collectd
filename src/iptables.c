/**
 * collectd - src/iptables.c
 * Copyright (C) 2007       Sjoerd van der Berg
 * Copyright (C) 2007-2010  Florian octo Forster
 * Copyright (C) 2009       Marco Chiappero
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; either version 2 of the License, or (at your
 * option) any later version.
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
 *  Sjoerd van der Berg <harekiet at users.sourceforge.net>
 *  Florian Forster <octo at collectd.org>
 *  Marco Chiappero <marco at absence.it>
 **/

#include "collectd.h"

#include "plugin.h"
#include "utils/common/common.h"

#include <libiptc/libip6tc.h>
#include <libiptc/libiptc.h>

#ifdef HAVE_SYS_CAPABILITY_H
#include <sys/capability.h>
#endif

/*
 * iptc_handle_t was available before libiptc was officially available as a
 * shared library. Note, that when the shared lib was introduced, the API and
 * ABI have changed slightly:
 * 'iptc_handle_t' used to be 'struct iptc_handle *' and most functions used
 * 'iptc_handle_t *' as an argument. Now, most functions use 'struct
 * iptc_handle *' (thus removing one level of pointer indirection).
 *
 * HAVE_IPTC_HANDLE_T is used to determine which API ought to be used. While
 * this is somewhat hacky, I didn't find better way to solve that :-/
 * -tokkee
 */
#ifndef HAVE_IPTC_HANDLE_T
typedef struct iptc_handle iptc_handle_t;
#endif
#ifndef HAVE_IP6TC_HANDLE_T
typedef struct ip6tc_handle ip6tc_handle_t;
#endif

/*
 * (Module-)Global variables
 */

enum protocol_version_e { IPV4, IPV6 };
typedef enum protocol_version_e protocol_version_t;

/*
 * Each table/chain combo that will be queried goes into this list
 */
typedef struct {
  protocol_version_t ip_version;
  char *table;
  char *chain;
  union {
    int num;
    char *comment;
  } rule;
  enum { RTYPE_NUM, RTYPE_COMMENT, RTYPE_COMMENT_ALL } rule_type;
  char *name;
} ip_chain_t;

static ip_chain_t **chain_list = NULL;
static size_t chain_num = 0;

enum {
  FAM_IO,
  FAM_PACKETS,
  FAM_MAX,
};

static metric_family_t const fams_template[FAM_MAX] = {
    [FAM_IO] =
        {
            .name = "iptables.rule.io",
            .help = "Bytes matched by the iptables rule.",
            .unit = "By",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_PACKETS] =
        {
            .name = "iptables.rule.packets",
            .help = "Packets matched by the iptables rule.",
            .unit = "{packet}",
            .type = METRIC_TYPE_COUNTER,
        },
};

static void iptables_chain_reset(ip_chain_t *cfg) {
  if (cfg == NULL)
    return;

  sfree(cfg->table);
  sfree(cfg->chain);
  sfree(cfg->name);

  if (cfg->rule_type == RTYPE_COMMENT) {
    sfree(cfg->rule.comment);
  }

  memset(cfg, 0, sizeof(*cfg));
}

static int iptables_chain_add(ip_chain_t const *cfg) {
  ip_chain_t **list =
      realloc(chain_list, (chain_num + 1) * sizeof(ip_chain_t *));
  if (list == NULL) {
    ERROR("realloc failed: %s", STRERRNO);
    return ENOMEM;
  }
  chain_list = list;

  ip_chain_t *entry = malloc(sizeof(*entry));
  if (entry == NULL) {
    ERROR("malloc failed: %s", STRERRNO);
    return ENOMEM;
  }
  memcpy(entry, cfg, sizeof(*entry));

  chain_list[chain_num] = entry;
  chain_num++;

  DEBUG("iptables plugin: Chain #%zu: table = %s; chain = %s;", chain_num,
        entry->table, entry->chain);

  return 0;
}

/* iptables_config_rule reads a <Rule ["name"]> block into rule. */
static int iptables_config_rule(oconfig_item_t const *ci, ip_chain_t *rule) {
  if (ci->values_num != 0) {
    int status = cf_util_get_string(ci, &rule->name);
    if (status != 0)
      return status;
  }

  int rule_num = 0;
  char *comment = NULL;

  for (int i = 0; i < ci->children_num; i++) {
    oconfig_item_t const *child = ci->children + i;

    if (strcasecmp(child->key, "Number") == 0) {
      int n = 0;
      int status = cf_util_get_int(child, &n);
      if (status != 0) {
        sfree(comment);
        return status;
      }

      if (n < 1) {
        ERROR("iptables plugin: \"Number\" must be at least 1.");
        sfree(comment);
        return EINVAL;
      }

      rule_num = n;
    } else if (strcasecmp(child->key, "Comment") == 0) {
      int status = cf_util_get_string(child, &comment);
      if (status != 0) {
        sfree(comment);
        return status;
      }
    } else {
      ERROR("iptables plugin: Unknown option in <Rule> block: \"%s\"",
            child->key);
      sfree(comment);
      return EINVAL;
    }
  }

  if (rule_num != 0 && comment != NULL) {
    ERROR("iptables plugin: A <Rule> block accepts only one \"Number\" or "
          "\"Comment\" option.");
    sfree(comment);
    return EINVAL;
  }

  if (rule_num == 0 && comment == NULL) {
    ERROR("iptables plugin: A <Rule> block requires a \"Number\" or a "
          "\"Comment\" option.");
    return EINVAL;
  }

  if (rule_num != 0) {
    rule->rule_type = RTYPE_NUM;
    rule->rule.num = rule_num;
  } else {
    rule->rule_type = RTYPE_COMMENT;
    rule->rule.comment = comment;
  }

  return 0;
} /* int iptables_config_rule */

/* iptables_config_add adds one selection to chain_list. If rule is NULL, all
 * rules with a comment are selected. */
static int iptables_config_add(protocol_version_t ip_version, char const *table,
                               char const *chain, oconfig_item_t const *rule) {
  ip_chain_t cfg = {
      .ip_version = ip_version,
      .table = strdup(table),
      .chain = strdup(chain),
      .rule_type = RTYPE_COMMENT_ALL,
  };
  if ((cfg.table == NULL) || (cfg.chain == NULL)) {
    ERROR("iptables plugin: strdup failed: %s", STRERRNO);
    iptables_chain_reset(&cfg);
    return ENOMEM;
  }

  int status = (rule != NULL) ? iptables_config_rule(rule, &cfg) : 0;
  if (status == 0)
    status = iptables_chain_add(&cfg);

  if (status != 0)
    iptables_chain_reset(&cfg);

  return status;
} /* int iptables_config_add */

/* iptables_config_chain handles `Chain "table" "chain"', with or without a
 * block of <Rule> children, and its IPv6 equivalent `Chain6'. */
static int iptables_config_chain(protocol_version_t ip_version,
                                 oconfig_item_t const *ci) {
  if ((ci->values_num != 2) || (ci->values[0].type != OCONFIG_TYPE_STRING) ||
      (ci->values[1].type != OCONFIG_TYPE_STRING)) {
    ERROR("iptables plugin: The \"%s\" option requires exactly two string "
          "arguments: a table and a chain.",
          ci->key);
    return EINVAL;
  }
  char const *table = ci->values[0].value.string;
  char const *chain = ci->values[1].value.string;

  if (ci->children_num == 0)
    return iptables_config_add(ip_version, table, chain, NULL);

  for (int i = 0; i < ci->children_num; i++) {
    oconfig_item_t const *child = ci->children + i;
    if (strcasecmp(child->key, "Rule") != 0) {
      ERROR("iptables plugin: Unknown option in <%s> block: \"%s\"", ci->key,
            child->key);
      return EINVAL;
    }

    int status = iptables_config_add(ip_version, table, chain, child);
    if (status != 0)
      return status;
  }

  return 0;
} /* int iptables_config_chain */

static int iptables_config(oconfig_item_t *ci) {
  for (int i = 0; i < ci->children_num; i++) {
    oconfig_item_t const *child = ci->children + i;

    int status = EINVAL;
    if (strcasecmp(child->key, "Chain") == 0)
      status = iptables_config_chain(IPV4, child);
    else if (strcasecmp(child->key, "Chain6") == 0)
      status = iptables_config_chain(IPV6, child);
    else {
      ERROR("iptables plugin: Unknown option: \"%s\"", child->key);
      return EINVAL;
    }

    if (status != 0)
      return status;
  }

  return 0;
} /* int iptables_config */

/* append_rule adds the counters of one rule to fams. The rule is identified by
 * its number if the chain is configured with one, and by its comment otherwise.
 * A configured name is added as an additional label. A rule whose comment is
 * not a valid label value is logged and skipped. */
static void append_rule(metric_family_t *fams, ip_chain_t const *chain,
                        char const *comment, uint64_t bytes, uint64_t packets) {
  metric_t m = {0};
  metric_label_set(&m, "network.type",
                   (chain->ip_version == IPV6) ? "ipv6" : "ipv4");
  metric_label_set(&m, "iptables.table", chain->table);
  metric_label_set(&m, "iptables.chain", chain->chain);

  if (chain->rule_type == RTYPE_NUM) {
    char num[16];
    ssnprintf(num, sizeof(num), "%d", chain->rule.num);
    metric_label_set(&m, "iptables.rule.number", num);
  } else {
    int status = metric_label_set(&m, "iptables.rule.comment", comment);
    if (status != 0) {
      ERROR("iptables plugin: Invalid rule comment in table \"%s\", chain "
            "\"%s\": %s",
            chain->table, chain->chain, STRERROR(status));
      metric_reset(&m);
      return;
    }
  }

  if (chain->name != NULL) {
    metric_label_set(&m, "iptables.rule.name", chain->name);
  }

  metric_family_append(&fams[FAM_IO], NULL, NULL, (value_t){.counter = bytes},
                       &m);
  metric_family_append(&fams[FAM_PACKETS], NULL, NULL,
                       (value_t){.counter = packets}, &m);
  metric_reset(&m);
} /* void append_rule */

/* submit6_match is called either once per rule (when selecting by rule number)
 * or once per match (when selecting by comment).
 * When called with a rule/match that matches the configuration, it adds the
 * counters of the rule to fams.
 * This needs to return `int' for IP6T_MATCH_ITERATE to work. */
static int submit6_match(const struct ip6t_entry_match *match,
                         const struct ip6t_entry *entry,
                         const ip_chain_t *chain, int rule_num,
                         metric_family_t *fams) {
  char const *comment = NULL;

  if (chain->rule_type == RTYPE_NUM) {
    if (chain->rule.num != rule_num)
      return 0;
  } else {
    char const *match_type = match->u.user.name;
    if (strcmp(match_type, "comment") != 0)
      return 0;

    comment = (char *)match->data;

    /* If a specific comment match has been configured, filter by the configured
     * value. Otherwise all rules with a "comment" match will be collected. */
    if ((chain->rule_type == RTYPE_COMMENT) &&
        (strcmp(chain->rule.comment, comment) != 0))
      return 0;
  }

  append_rule(fams, chain, comment, entry->counters.bcnt, entry->counters.pcnt);

  return 0;
} /* int submit6_match */

/* submit_match is called either once per rule (when selecting by rule number)
 * or once per match (when selecting by comment).
 * When called with a rule/match that matches the configuration, it adds the
 * counters of the rule to fams.
 * This needs to return `int' for IPT_MATCH_ITERATE to work. */
static int submit_match(const struct ipt_entry_match *match,
                        const struct ipt_entry *entry, const ip_chain_t *chain,
                        int rule_num, metric_family_t *fams) {
  char const *comment = NULL;

  if (chain->rule_type == RTYPE_NUM) {
    if (chain->rule.num != rule_num)
      return 0;
  } else {
    char const *match_type = match->u.user.name;
    if (strcmp(match_type, "comment") != 0)
      return 0;

    comment = (char *)match->data;

    /* If a specific comment match has been configured, filter by the configured
     * value. Otherwise all rules with a "comment" match will be collected. */
    if ((chain->rule_type == RTYPE_COMMENT) &&
        (strcmp(chain->rule.comment, comment) != 0))
      return 0;
  }

  append_rule(fams, chain, comment, entry->counters.bcnt, entry->counters.pcnt);

  return 0;
} /* int submit_match */

/* ipv6 submit_chain */
static void submit6_chain(ip6tc_handle_t *handle, ip_chain_t *chain,
                          metric_family_t *fams) {
  /* Find first rule for chain and use the iterate macro */
  /* NULL with errno unset means the chain is empty. */
  errno = 0;
  const struct ip6t_entry *entry = ip6tc_first_rule(chain->chain, handle);
  if (entry == NULL && errno != 0) {
    ERROR("iptables plugin: ip6tc_first_rule failed: %s",
          ip6tc_strerror(errno));
    return;
  }

  int rule_num = 1;
  while (entry) {
    if (chain->rule_type == RTYPE_NUM) {
      submit6_match(NULL, entry, chain, rule_num, fams);
    } else {
      IP6T_MATCH_ITERATE(entry, submit6_match, entry, chain, rule_num, fams);
    }

    entry = ip6tc_next_rule(entry, handle);
    rule_num++;
  } /* while (entry) */
}

/* ipv4 submit_chain */
static void submit_chain(iptc_handle_t *handle, ip_chain_t *chain,
                         metric_family_t *fams) {

  /* Find first rule for chain and use the iterate macro */
  /* NULL with errno unset means the chain is empty. */
  errno = 0;
  struct ipt_entry const *entry = iptc_first_rule(chain->chain, handle);
  if (entry == NULL && errno != 0) {
    ERROR("iptables plugin: iptc_first_rule failed: %s", iptc_strerror(errno));
    return;
  }

  int rule_num = 1;
  while (entry) {
    if (chain->rule_type == RTYPE_NUM) {
      submit_match(NULL, entry, chain, rule_num, fams);
    } else {
      IPT_MATCH_ITERATE(entry, submit_match, entry, chain, rule_num, fams);
    }

    entry = iptc_next_rule(entry, handle);
    rule_num++;
  } /* while (entry) */
}

static int iptables_read(void) {
  size_t num_failures = 0;
  ip_chain_t *chain;

  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  /* Init the iptc handle structure and query the correct table */
  for (size_t i = 0; i < chain_num; i++) {
    chain = chain_list[i];

    if (!chain) {
      DEBUG("iptables plugin: chain == NULL");
      continue;
    }

    if (chain->ip_version == IPV4) {
#ifdef HAVE_IPTC_HANDLE_T
      iptc_handle_t _handle;
      iptc_handle_t *handle = &_handle;

      *handle = iptc_init(chain->table);
#else
      iptc_handle_t *handle;
      handle = iptc_init(chain->table);
#endif

      if (!handle) {
        ERROR("iptables plugin: iptc_init (%s) failed: %s", chain->table,
              iptc_strerror(errno));
        num_failures++;
        continue;
      }

      submit_chain(handle, chain, fams);
      iptc_free(handle);
    } else if (chain->ip_version == IPV6) {
#ifdef HAVE_IP6TC_HANDLE_T
      ip6tc_handle_t _handle;
      ip6tc_handle_t *handle = &_handle;

      *handle = ip6tc_init(chain->table);
#else
      ip6tc_handle_t *handle;
      handle = ip6tc_init(chain->table);
#endif
      if (!handle) {
        ERROR("iptables plugin: ip6tc_init (%s) failed: %s", chain->table,
              ip6tc_strerror(errno));
        num_failures++;
        continue;
      }

      submit6_chain(handle, chain, fams);
      ip6tc_free(handle);
    } else
      num_failures++;
  } /* for (i = 0 .. chain_num) */

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(fams); i++) {
    int status = plugin_dispatch_metric_family(&fams[i]);
    if (status != 0) {
      ERROR("iptables plugin: plugin_dispatch_metric_family failed: %s",
            STRERROR(status));
    }
    metric_family_metric_reset(&fams[i]);
  }

  return (num_failures < chain_num) ? 0 : -1;
} /* int iptables_read */

static int iptables_shutdown(void) {
  for (size_t i = 0; i < chain_num; i++) {
    iptables_chain_reset(chain_list[i]);
    sfree(chain_list[i]);
  }
  sfree(chain_list);

  return 0;
} /* int iptables_shutdown */

static int iptables_init(void) {
#if defined(HAVE_SYS_CAPABILITY_H) && defined(CAP_NET_ADMIN)
  if (check_capability(CAP_NET_ADMIN) != 0) {
    if (getuid() == 0)
      WARNING("iptables plugin: Running collectd as root, but the "
              "CAP_NET_ADMIN capability is missing. The plugin's read "
              "function will probably fail. Is your init system dropping "
              "capabilities?");
    else
      WARNING("iptables plugin: collectd doesn't have the CAP_NET_ADMIN "
              "capability. If you don't want to run collectd as root, try "
              "running \"setcap cap_net_admin=ep\" on the collectd binary.");
  }
#endif
  return 0;
} /* int iptables_init */

void module_register(void) {
  plugin_register_complex_config("iptables", iptables_config);
  plugin_register_init("iptables", iptables_init);
  plugin_register_read("iptables", iptables_read);
  plugin_register_shutdown("iptables", iptables_shutdown);
} /* void module_register */
