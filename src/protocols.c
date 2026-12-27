/**
 * collectd - src/protocols.c
 * Copyright (C) 2009-2026  Florian octo Forster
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
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 *
 * Authors:
 *   Florian octo Forster <octo at collectd.org>
 **/

#include "collectd.h"

#include "plugin.h"
#include "utils/common/common.h"
#include "utils/ignorelist/ignorelist.h"

#if !KERNEL_LINUX
#error "No applicable input method."
#endif

/*
 * Global variables
 */
static const char *config_keys[] = {
    "Value",
    "IgnoreSelected",
    "ReportUnmapped",
};
static int config_keys_num = STATIC_ARRAY_SIZE(config_keys);

static ignorelist_t *values_list;
static bool report_unmapped;

/* Label names from the OpenTelemetry semantic conventions. */
static char const *const transport_label = "network.transport";
static char const *const direction_label = "network.io.direction";
static char const *const error_type_label = "error.type";

/* Namespaced label names, in the style of the "system.memory.linux.*"
 * families of the semantic conventions. */
static char const *const connection_event_label =
    "system.network.linux.tcp.connection.event";
static char const *const icmp_type_label = "system.network.linux.icmp.type";
static char const *const reassembly_outcome_label =
    "system.network.linux.ip.reassembly.outcome";
static char const *const fragmentation_outcome_label =
    "system.network.linux.ip.fragmentation.outcome";
static char const *const protocol_label = "system.network.linux.protocol";
static char const *const statistic_label = "system.network.linux.statistic";

enum {
  FAM_SKIPPED = -1,
  FAM_PACKETS,
  FAM_ERRORS,
  FAM_DROPPED,
  FAM_CONNECTIONS,
  FAM_RETRANSMITS,
  FAM_REASSEMBLY,
  FAM_FRAGMENTATION,
  FAM_ICMP_MESSAGES,
  FAM_UNMAPPED,
  FAM_MAX,
};

static metric_family_t const fams_template[FAM_MAX] = {
    [FAM_PACKETS] =
        {
            .name = "system.network.linux.protocol.packets",
            .help = "Packets handled by a network protocol, by direction.",
            .unit = "{packet}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_ERRORS] =
        {
            .name = "system.network.linux.protocol.errors",
            .help = "Errors seen by a network protocol, by type.",
            .unit = "{error}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_DROPPED] =
        {
            .name = "system.network.linux.protocol.dropped",
            .help = "Packets that a network protocol dropped or discarded, by "
                    "direction.",
            .unit = "{packet}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_CONNECTIONS] =
        {
            .name = "system.network.linux.tcp.connections",
            .help = "TCP connection establishment outcomes.",
            .unit = "{connection}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_RETRANSMITS] =
        {
            .name = "system.network.linux.tcp.retransmits",
            .help = "TCP segments that had to be retransmitted.",
            .unit = "{segment}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_REASSEMBLY] =
        {
            .name = "system.network.linux.ip.reassembly",
            .help = "IPv4 datagrams reassembled from fragments, by outcome.",
            .unit = "{datagram}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_FRAGMENTATION] =
        {
            .name = "system.network.linux.ip.fragmentation",
            .help = "IPv4 datagrams passed to the fragmentation code, by "
                    "outcome.",
            .unit = "{packet}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_ICMP_MESSAGES] =
        {
            .name = "system.network.linux.icmp.messages",
            .help = "ICMP messages sent and received, by message type.",
            .unit = "{message}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_UNMAPPED] =
        {
            .name = "system.network.linux.protocol.statistic",
            .help =
                "Counters of the kernel's per-protocol statistics that have "
                "no dedicated metric. Statistics have protocol-specific "
                "meanings and must not be summed.",
            .unit = "1",
            .type = METRIC_TYPE_COUNTER,
        },
};

/* Maps one field of a /proc/net/snmp or /proc/net/netstat section onto a
 * metric family and the values of its labels. The table is sorted by
 * protocols_init so that protocols_lookup can use bsearch(3). */
typedef struct {
  char const *section;   /* Section name, e.g. "Tcp". */
  char const *field;     /* Field name, e.g. "InSegs". */
  int fam;               /* FAM_SKIPPED or one of FAM_*. */
  char const *transport; /* Value of the network.transport label, or NULL. */
  char const *direction; /* Value of the network.io.direction label, or NULL. */
  char const *sub;       /* Value of the family's third label (error.type,
                            connection event, ICMP type or outcome), or NULL. */
} protocols_map_t;

static protocols_map_t protocols_map[] = {
    /* Ip: kernel configuration (Forwarding, DefaultTTL, ReasmTimeout) is
     * skipped; OutRequests is a subset of OutTransmits and InDelivers a
     * subset of InReceives, so both are reported unmapped only. */
    {"Ip", "Forwarding", FAM_SKIPPED, NULL, NULL, NULL},
    {"Ip", "DefaultTTL", FAM_SKIPPED, NULL, NULL, NULL},
    {"Ip", "ReasmTimeout", FAM_SKIPPED, NULL, NULL, NULL},
    {"Ip", "InReceives", FAM_PACKETS, "ipv4", "receive", NULL},
    {"Ip", "OutTransmits", FAM_PACKETS, "ipv4", "transmit", NULL},
    {"Ip", "InHdrErrors", FAM_ERRORS, "ipv4", "receive", "header"},
    {"Ip", "InAddrErrors", FAM_ERRORS, "ipv4", "receive", "address"},
    {"Ip", "InUnknownProtos", FAM_ERRORS, "ipv4", "receive",
     "unknown_protocol"},
    {"Ip", "InDiscards", FAM_DROPPED, "ipv4", "receive", NULL},
    {"Ip", "OutDiscards", FAM_DROPPED, "ipv4", "transmit", NULL},
    {"Ip", "OutNoRoutes", FAM_DROPPED, "ipv4", "transmit", NULL},
    {"Ip", "ReasmReqds", FAM_REASSEMBLY, NULL, NULL, "required"},
    {"Ip", "ReasmOKs", FAM_REASSEMBLY, NULL, NULL, "reassembled"},
    {"Ip", "ReasmFails", FAM_REASSEMBLY, NULL, NULL, "failed"},
    {"Ip", "FragOKs", FAM_FRAGMENTATION, NULL, NULL, "fragmented"},
    {"Ip", "FragFails", FAM_FRAGMENTATION, NULL, NULL, "failed"},
    {"Ip", "FragCreates", FAM_FRAGMENTATION, NULL, NULL, "created"},

    /* Icmp: the per-type counters of the IcmpMsg section report the same
     * events with numeric types and are left unmapped. */
    {"Icmp", "InMsgs", FAM_PACKETS, "icmp", "receive", NULL},
    {"Icmp", "OutMsgs", FAM_PACKETS, "icmp", "transmit", NULL},
    {"Icmp", "InErrors", FAM_ERRORS, "icmp", "receive", "generic"},
    {"Icmp", "OutErrors", FAM_ERRORS, "icmp", "transmit", "generic"},
    {"Icmp", "InCsumErrors", FAM_ERRORS, "icmp", "receive", "checksum"},
    {"Icmp", "OutRateLimitGlobal", FAM_ERRORS, "icmp", "transmit",
     "rate_limit_global"},
    {"Icmp", "OutRateLimitHost", FAM_ERRORS, "icmp", "transmit",
     "rate_limit_host"},
    {"Icmp", "InDestUnreachs", FAM_ICMP_MESSAGES, NULL, "receive",
     "dest_unreachable"},
    {"Icmp", "OutDestUnreachs", FAM_ICMP_MESSAGES, NULL, "transmit",
     "dest_unreachable"},
    {"Icmp", "InTimeExcds", FAM_ICMP_MESSAGES, NULL, "receive",
     "time_exceeded"},
    {"Icmp", "OutTimeExcds", FAM_ICMP_MESSAGES, NULL, "transmit",
     "time_exceeded"},
    {"Icmp", "InParmProbs", FAM_ICMP_MESSAGES, NULL, "receive",
     "parameter_problem"},
    {"Icmp", "OutParmProbs", FAM_ICMP_MESSAGES, NULL, "transmit",
     "parameter_problem"},
    {"Icmp", "InSrcQuenchs", FAM_ICMP_MESSAGES, NULL, "receive",
     "source_quench"},
    {"Icmp", "OutSrcQuenchs", FAM_ICMP_MESSAGES, NULL, "transmit",
     "source_quench"},
    {"Icmp", "InRedirects", FAM_ICMP_MESSAGES, NULL, "receive", "redirect"},
    {"Icmp", "OutRedirects", FAM_ICMP_MESSAGES, NULL, "transmit", "redirect"},
    {"Icmp", "InEchos", FAM_ICMP_MESSAGES, NULL, "receive", "echo_request"},
    {"Icmp", "OutEchos", FAM_ICMP_MESSAGES, NULL, "transmit", "echo_request"},
    {"Icmp", "InEchoReps", FAM_ICMP_MESSAGES, NULL, "receive", "echo_reply"},
    {"Icmp", "OutEchoReps", FAM_ICMP_MESSAGES, NULL, "transmit", "echo_reply"},
    {"Icmp", "InTimestamps", FAM_ICMP_MESSAGES, NULL, "receive",
     "timestamp_request"},
    {"Icmp", "OutTimestamps", FAM_ICMP_MESSAGES, NULL, "transmit",
     "timestamp_request"},
    {"Icmp", "InTimestampReps", FAM_ICMP_MESSAGES, NULL, "receive",
     "timestamp_reply"},
    {"Icmp", "OutTimestampReps", FAM_ICMP_MESSAGES, NULL, "transmit",
     "timestamp_reply"},
    {"Icmp", "InAddrMasks", FAM_ICMP_MESSAGES, NULL, "receive",
     "address_mask_request"},
    {"Icmp", "OutAddrMasks", FAM_ICMP_MESSAGES, NULL, "transmit",
     "address_mask_request"},
    {"Icmp", "InAddrMaskReps", FAM_ICMP_MESSAGES, NULL, "receive",
     "address_mask_reply"},
    {"Icmp", "OutAddrMaskReps", FAM_ICMP_MESSAGES, NULL, "transmit",
     "address_mask_reply"},

    /* Tcp: RtoAlgorithm, RtoMin, RtoMax and MaxConn are kernel
     * configuration, CurrEstab is reported by the tcpconns plugin as
     * system.network.connection.count. */
    {"Tcp", "RtoAlgorithm", FAM_SKIPPED, NULL, NULL, NULL},
    {"Tcp", "RtoMin", FAM_SKIPPED, NULL, NULL, NULL},
    {"Tcp", "RtoMax", FAM_SKIPPED, NULL, NULL, NULL},
    {"Tcp", "MaxConn", FAM_SKIPPED, NULL, NULL, NULL},
    {"Tcp", "CurrEstab", FAM_SKIPPED, NULL, NULL, NULL},
    {"Tcp", "ActiveOpens", FAM_CONNECTIONS, NULL, NULL, "active_open"},
    {"Tcp", "PassiveOpens", FAM_CONNECTIONS, NULL, NULL, "passive_open"},
    {"Tcp", "AttemptFails", FAM_CONNECTIONS, NULL, NULL, "attempt_failed"},
    {"Tcp", "EstabResets", FAM_CONNECTIONS, NULL, NULL, "reset"},
    {"Tcp", "InSegs", FAM_PACKETS, "tcp", "receive", NULL},
    {"Tcp", "OutSegs", FAM_PACKETS, "tcp", "transmit", NULL},
    {"Tcp", "RetransSegs", FAM_RETRANSMITS, NULL, NULL, NULL},
    {"Tcp", "InErrs", FAM_ERRORS, "tcp", "receive", "generic"},
    {"Tcp", "InCsumErrors", FAM_ERRORS, "tcp", "receive", "checksum"},

    /* Udp and UdpLite report the same fields. */
    {"Udp", "InDatagrams", FAM_PACKETS, "udp", "receive", NULL},
    {"Udp", "OutDatagrams", FAM_PACKETS, "udp", "transmit", NULL},
    {"Udp", "NoPorts", FAM_ERRORS, "udp", "receive", "port_unreachable"},
    {"Udp", "InErrors", FAM_ERRORS, "udp", "receive", "generic"},
    {"Udp", "RcvbufErrors", FAM_ERRORS, "udp", "receive",
     "receive_buffer_full"},
    {"Udp", "SndbufErrors", FAM_ERRORS, "udp", "transmit", "send_buffer_full"},
    {"Udp", "InCsumErrors", FAM_ERRORS, "udp", "receive", "checksum"},
    {"Udp", "IgnoredMulti", FAM_DROPPED, "udp", "receive", NULL},
    {"Udp", "MemErrors", FAM_ERRORS, "udp", "receive", "memory"},
    {"UdpLite", "InDatagrams", FAM_PACKETS, "udp_lite", "receive", NULL},
    {"UdpLite", "OutDatagrams", FAM_PACKETS, "udp_lite", "transmit", NULL},
    {"UdpLite", "NoPorts", FAM_ERRORS, "udp_lite", "receive",
     "port_unreachable"},
    {"UdpLite", "InErrors", FAM_ERRORS, "udp_lite", "receive", "generic"},
    {"UdpLite", "RcvbufErrors", FAM_ERRORS, "udp_lite", "receive",
     "receive_buffer_full"},
    {"UdpLite", "SndbufErrors", FAM_ERRORS, "udp_lite", "transmit",
     "send_buffer_full"},
    {"UdpLite", "InCsumErrors", FAM_ERRORS, "udp_lite", "receive", "checksum"},
    {"UdpLite", "IgnoredMulti", FAM_DROPPED, "udp_lite", "receive", NULL},
    {"UdpLite", "MemErrors", FAM_ERRORS, "udp_lite", "receive", "memory"},
};

static int protocols_map_compare(void const *a, void const *b) {
  protocols_map_t const *map_a = a;
  protocols_map_t const *map_b = b;

  int status = strcmp(map_a->section, map_b->section);
  if (status != 0) {
    return status;
  }

  return strcmp(map_a->field, map_b->field);
} /* int protocols_map_compare */

/*
 * Functions
 */
static int protocols_config(const char *key, const char *value) {
  if (values_list == NULL)
    values_list = ignorelist_create(/* invert = */ 1);

  if (strcasecmp(key, "Value") == 0) {
    ignorelist_add(values_list, value);
  } else if (strcasecmp(key, "IgnoreSelected") == 0) {
    int invert = 1;
    if (IS_TRUE(value))
      invert = 0;
    ignorelist_set_invert(values_list, invert);
  } else if (strcasecmp(key, "ReportUnmapped") == 0) {
    report_unmapped = IS_TRUE(value);
  } else {
    return -1;
  }

  return 0;
} /* int protocols_config */

/* Returns the name of the family's "sub" label, or NULL if the family has
 * none. */
static char const *protocols_sub_label(int fam) {
  switch (fam) {
  case FAM_ERRORS:
    return error_type_label;
  case FAM_CONNECTIONS:
    return connection_event_label;
  case FAM_ICMP_MESSAGES:
    return icmp_type_label;
  case FAM_REASSEMBLY:
    return reassembly_outcome_label;
  case FAM_FRAGMENTATION:
    return fragmentation_outcome_label;
  }
  return NULL;
}

static void protocols_append(metric_family_t fams[static FAM_MAX], int fam,
                             char const *transport, char const *direction,
                             char const *sub, value_t value) {
  metric_t m = {0};

  if (transport != NULL)
    metric_label_set(&m, transport_label, transport);
  if (direction != NULL)
    metric_label_set(&m, direction_label, direction);
  if (sub != NULL)
    metric_label_set(&m, protocols_sub_label(fam), sub);

  m.value = value;
  metric_family_metric_append(&fams[fam], m);

  metric_reset(&m);
} /* void protocols_append */

/* Converts a CamelCase string to snake_case, e.g. "ListenDrops" to
 * "listen_drops". "dst_size" must be at least twice the length of "src",
 * plus one. */
static void protocols_snake_case(char *dst, size_t dst_size, char const *src) {
  size_t j = 0;
  for (size_t i = 0; (src[i] != 0) && (j < (dst_size - 1)); i++) {
    bool new_word = (i > 0) && isupper((unsigned char)src[i]) &&
                    (islower((unsigned char)src[i - 1]) ||
                     isdigit((unsigned char)src[i - 1]) ||
                     islower((unsigned char)src[i + 1]));
    if (new_word && (j < (dst_size - 2)))
      dst[j++] = '_';
    dst[j++] = (char)tolower((unsigned char)src[i]);
  }
  dst[j] = 0;
} /* void protocols_snake_case */

static int protocols_init(void) {
  qsort(protocols_map, STATIC_ARRAY_SIZE(protocols_map),
        sizeof(protocols_map[0]), protocols_map_compare);
  return 0;
} /* int protocols_init */

static protocols_map_t const *protocols_lookup(char const *section,
                                               char const *field) {
  protocols_map_t key = {
      .section = section,
      .field = field,
  };

  return bsearch(&key, protocols_map, STATIC_ARRAY_SIZE(protocols_map),
                 sizeof(protocols_map[0]), protocols_map_compare);
} /* protocols_map_t const *protocols_lookup */

/* Appends the value of one field of "<section>" to "fams". */
static void protocols_submit_value(metric_family_t fams[static FAM_MAX],
                                   char const *section, char const *field,
                                   char const *str_value) {
  protocols_map_t const *entry = protocols_lookup(section, field);

  if ((entry != NULL) && (entry->fam == FAM_SKIPPED))
    return;

  if ((entry == NULL) && !report_unmapped) {
    DEBUG("protocols plugin: %s:%s is not mapped to a metric.", section, field);
    return;
  }

  value_t v = {0};
  if (parse_value(str_value, &v, METRIC_TYPE_COUNTER) != 0) {
    DEBUG("protocols plugin: Unable to parse the value of %s:%s: \"%s\".",
          section, field, str_value);
    return;
  }

  if (entry != NULL) {
    protocols_append(fams, entry->fam, entry->transport, entry->direction,
                     entry->sub, v);
    return;
  }

  char section_snake[2 * strlen(section) + 1];
  protocols_snake_case(section_snake, sizeof(section_snake), section);

  char field_snake[2 * strlen(field) + 1];
  protocols_snake_case(field_snake, sizeof(field_snake), field);

  metric_t m = {0};
  metric_label_set(&m, protocol_label, section_snake);
  metric_label_set(&m, statistic_label, field_snake);
  m.value = v;
  metric_family_metric_append(&fams[FAM_UNMAPPED], m);
  metric_reset(&m);
} /* void protocols_submit_value */

static int read_file(char const *path, metric_family_t fams[static FAM_MAX]) {
  FILE *fh = fopen(path, "r");
  if (fh == NULL) {
    ERROR("protocols plugin: fopen (%s) failed: %s.", path, STRERRNO);
    return -1;
  }

  char key_buffer[4096];
  char value_buffer[4096];

  int status = -1;
  while (42) {
    clearerr(fh);
    char *key_ptr = fgets(key_buffer, sizeof(key_buffer), fh);
    if (key_ptr == NULL) {
      if (feof(fh) != 0) {
        status = 0;
        break;
      } else if (ferror(fh) != 0) {
        ERROR("protocols plugin: Reading from %s failed.", path);
        break;
      } else {
        ERROR("protocols plugin: fgets failed for an unknown reason.");
        break;
      }
    } /* if (key_ptr == NULL) */

    char *value_ptr = fgets(value_buffer, sizeof(value_buffer), fh);
    if (value_ptr == NULL) {
      ERROR("protocols plugin: read_file (%s): Could not read values line.",
            path);
      break;
    }

    key_ptr = strchr(key_buffer, ':');
    if (key_ptr == NULL) {
      ERROR("protocols plugin: Could not find protocol name in keys line.");
      break;
    }
    *key_ptr = 0;
    key_ptr++;

    value_ptr = strchr(value_buffer, ':');
    if (value_ptr == NULL) {
      ERROR("protocols plugin: Could not find protocol name "
            "in values line.");
      break;
    }
    *value_ptr = 0;
    value_ptr++;

    if (strcmp(key_buffer, value_buffer) != 0) {
      ERROR("protocols plugin: Protocol names in keys and values lines "
            "don't match: `%s' vs. `%s'.",
            key_buffer, value_buffer);
      break;
    }

    char *key_fields[256];
    int key_fields_num =
        strsplit(key_ptr, key_fields, STATIC_ARRAY_SIZE(key_fields));
    char *value_fields[256];
    int value_fields_num =
        strsplit(value_ptr, value_fields, STATIC_ARRAY_SIZE(value_fields));

    if (key_fields_num != value_fields_num) {
      ERROR("protocols plugin: Number of fields in keys and values lines "
            "don't match: %i vs. %i.",
            key_fields_num, value_fields_num);
      break;
    }

    for (int i = 0; i < key_fields_num; i++) {
      if (values_list != NULL) {
        char match_name[2 * DATA_MAX_NAME_LEN];

        ssnprintf(match_name, sizeof(match_name), "%s:%s", key_buffer,
                  key_fields[i]);

        if (ignorelist_match(values_list, match_name))
          continue;
      } /* if (values_list != NULL) */

      protocols_submit_value(fams, key_buffer, key_fields[i], value_fields[i]);
    } /* for (i = 0; i < key_fields_num; i++) */
  }   /* while (42) */

  fclose(fh);

  return status;
} /* int read_file */

static int protocols_read(void) {
  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  int success = 0;

  char proc_net_snmp[PATH_MAX] = {0};
  ssnprintf(proc_net_snmp, sizeof(proc_net_snmp), "%s/net/snmp", proc_dir());

  if (read_file(proc_net_snmp, fams) == 0)
    success++;

  char proc_net_netstat[PATH_MAX] = {0};
  ssnprintf(proc_net_netstat, sizeof(proc_net_netstat), "%s/net/netstat",
            proc_dir());

  if (read_file(proc_net_netstat, fams) == 0)
    success++;

  int status = (success == 0) ? -1 : 0;

  for (size_t i = 0; i < FAM_MAX; i++) {
    int err = plugin_dispatch_metric_family(&fams[i]);
    if (err != 0) {
      ERROR("protocols plugin: plugin_dispatch_metric_family(\"%s\") "
            "failed: %s",
            fams[i].name, STRERROR(err));
      status = err;
    }

    metric_family_metric_reset(&fams[i]);
  }

  return status;
} /* int protocols_read */

void module_register(void) {
  plugin_register_config("protocols", protocols_config, config_keys,
                         config_keys_num);
  plugin_register_init("protocols", protocols_init);
  plugin_register_read("protocols", protocols_read);
} /* void module_register */
