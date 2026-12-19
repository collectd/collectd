/**
 * collectd - src/ethstat.c
 * Copyright (C) 2011       Cyril Feraudet
 * Copyright (C) 2012       Florian "octo" Forster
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
 *   Cyril Feraudet <cyril at feraudet.com>
 *   Florian "octo" Forster <octo@collectd.org>
 *   Bartlomiej Kotlowski <bartlomiej.kotlowski@intel.com>
 **/

#include "collectd.h"

#include "plugin.h"
#include "utils/common/common.h"
#include "utils/ignorelist/ignorelist.h"
#include "utils/strset/strset.h"
#include <dirent.h>
#include <stdbool.h>

#if HAVE_SYS_IOCTL_H
#include <sys/ioctl.h>
#endif
#if HAVE_NET_IF_H
#include <net/if.h>
#endif
#if HAVE_LINUX_SOCKIOS_H
#include <linux/sockios.h>
#endif
#if HAVE_LINUX_ETHTOOL_H
#include <linux/ethtool.h>
#endif

#define SOURCE_ETH "ethtool"
#define SOURCE_SYSFS "sysfs"

#define INVALID_NAME false
#define VALID_NAME true

enum {
  FAM_IO,
  FAM_PACKETS,
  FAM_DROPPED,
  FAM_NETWORK_ERRORS,
  FAM_HW_ERRORS,
  FAM_BROADCAST_PACKETS,
  FAM_MULTICAST_PACKETS,
  FAM_SMBUS_PACKETS,
  FAM_SMBUS_DROPPED,
  FAM_FLOW_CONTROL,
  FAM_OFFLOAD_CHECKSUM,
  FAM_OFFLOAD_TCP_SEG,
  FAM_COLLISIONS,
  FAM_DEFERRED,
  FAM_HEADER_SPLIT,
  FAM_RESTART_QUEUE,
  FAM_MAX,
};

static metric_family_t const fams_template[FAM_MAX] = {
    [FAM_IO] =
        {
            .name = "system.network.io",
            .help = "Bytes transmitted and received by the network interface.",
            .unit = "By",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_PACKETS] =
        {
            .name = "system.network.packets",
            .help =
                "Packets transmitted and received by the network interface.",
            .unit = "{packet}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_DROPPED] =
        {
            .name = "system.network.dropped",
            .help = "Packets dropped by the network interface.",
            .unit = "{packet}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_NETWORK_ERRORS] =
        {
            .name = "system.network.errors",
            .help = "Total transmit and receive errors reported by the network "
                    "interface.",
            .unit = "{error}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_HW_ERRORS] =
        {
            .name = "hw.errors",
            .help = "Number of errors encountered by the network interface.",
            .unit = "{error}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_BROADCAST_PACKETS] =
        {
            .name = "hw.network.broadcast.packets",
            .help = "Broadcast packets transmitted and received by the network "
                    "interface.",
            .unit = "{packet}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_MULTICAST_PACKETS] =
        {
            .name = "hw.network.multicast.packets",
            .help = "Multicast packets transmitted and received by the network "
                    "interface.",
            .unit = "{packet}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_SMBUS_PACKETS] =
        {
            .name = "hw.network.smbus.packets",
            .help = "Packets transmitted and received over the SMBus "
                    "management interface.",
            .unit = "{packet}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_SMBUS_DROPPED] =
        {
            .name = "hw.network.smbus.dropped",
            .help = "Packets dropped on the SMBus management interface.",
            .unit = "{packet}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_FLOW_CONTROL] =
        {
            .name = "hw.network.flow_control",
            .help = "Ethernet flow control (PAUSE) frames transmitted and "
                    "received.",
            .unit = "{frame}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_OFFLOAD_CHECKSUM] =
        {
            .name = "hw.network.offload.checksum",
            .help = "Packets processed by hardware checksum offloading.",
            .unit = "{packet}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_OFFLOAD_TCP_SEG] =
        {
            .name = "hw.network.offload.tcp_segmentation",
            .help = "Packets processed by hardware TCP segmentation "
                    "offloading (TSO).",
            .unit = "{packet}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_COLLISIONS] =
        {
            .name = "hw.network.collisions",
            .help = "Collisions encountered during packet transmission.",
            .unit = "{collision}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_DEFERRED] =
        {
            .name = "hw.network.deferred",
            .help = "Packets whose transmission was deferred due to medium "
                    "contention.",
            .unit = "{packet}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_HEADER_SPLIT] =
        {
            .name = "hw.network.header_split",
            .help = "Received packets where the NIC split headers and payload "
                    "into separate buffers.",
            .unit = "{packet}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_RESTART_QUEUE] =
        {
            .name = "hw.network.queue.restarts",
            .help = "Times the transmit queue was restarted after being "
                    "stopped.",
            .unit = "{restart}",
            .type = METRIC_TYPE_COUNTER,
        },
};

char const *const error_type_label = "error.type";

typedef struct {
  char const *name; /* without rx_ / tx_ prefix. */
  int family_index;
  char const *label_name;
  char const *label_value;
  bool disabled;
} metric_config_t;

static metric_config_t const metrics[] = {
    {"abort_late_coll", FAM_HW_ERRORS, error_type_label, "late_collision"},
    {"aborted_errors", FAM_HW_ERRORS, error_type_label, "aborted"},
    {"align_errors", FAM_HW_ERRORS, error_type_label, "align"},
    {"alloc_rx_buff_failed", FAM_HW_ERRORS, error_type_label,
     "buffer_alloc_failed"},
    {"broadcast", FAM_BROADCAST_PACKETS},
    {"bytes", FAM_IO},
    {"carrier_errors", FAM_HW_ERRORS, error_type_label, "carrier"},
    /* Sum of `tx_single_coll_ok` and `tx_multi_coll_ok`.
     * Skip to avoid double counting. */
    {"collisions", FAM_COLLISIONS, "type", "total", .disabled = true},
    {"corr_ecc_errors", FAM_HW_ERRORS, error_type_label, "ecc_correctable"},
    {"crc_errors", FAM_HW_ERRORS, error_type_label, "crc"},
    {"csum_offload_errors", FAM_OFFLOAD_CHECKSUM, "outcome", "failure"},
    {"csum_offload_good", FAM_OFFLOAD_CHECKSUM, "outcome", "success"},
    {"deferred_ok", FAM_DEFERRED},
    {"dma_failed", FAM_HW_ERRORS, error_type_label, "dma_failed"},
    {"dropped", FAM_DROPPED},
    {"dropped_smbus", FAM_SMBUS_DROPPED},
    {"errors", FAM_NETWORK_ERRORS},
    {"fifo_errors", FAM_HW_ERRORS, error_type_label, "fifo"},
    {"flow_control_xoff", FAM_FLOW_CONTROL, "type", "xoff"},
    {"flow_control_xon", FAM_FLOW_CONTROL, "type", "xon"},
    {"frame_errors", FAM_HW_ERRORS, error_type_label, "frame"},
    {"header_split", FAM_HEADER_SPLIT},
    {"heartbeat_errors", FAM_HW_ERRORS, error_type_label, "heartbeat"},
    {"hwtstamp_cleared", FAM_HW_ERRORS, error_type_label, "hwtstamp_cleared"},
    {"hwtstamp_skipped", FAM_HW_ERRORS, error_type_label, "hwtstamp_skipped"},
    {"hwtstamp_timeouts", FAM_HW_ERRORS, error_type_label, "hwtstamp_timeout"},
    /* Sum of `rx_short_length_errors` and `rx_long_length_errors`.
     * Skip to avoid double counting. */
    {"length_errors", FAM_HW_ERRORS, error_type_label, "length",
     .disabled = true},
    {"long_length_errors", FAM_HW_ERRORS, error_type_label, "long_length"},
    {"missed_errors", FAM_HW_ERRORS, error_type_label, "missed"},
    {"multi_coll_ok", FAM_COLLISIONS, "type", "multiple"},
    {"multicast", FAM_MULTICAST_PACKETS},
    {"no_buffer_count", FAM_HW_ERRORS, error_type_label, "no_buffer"},
    {"over_errors", FAM_HW_ERRORS, error_type_label, "overflow"},
    {"packets", FAM_PACKETS},
    {"restart_queue", FAM_RESTART_QUEUE},
    {"short_length_errors", FAM_HW_ERRORS, error_type_label, "short_length"},
    {"single_coll_ok", FAM_COLLISIONS, "type", "single"},
    {"smbus", FAM_SMBUS_PACKETS},
    {"tcp_seg_failed", FAM_OFFLOAD_TCP_SEG, "outcome", "failure"},
    {"tcp_seg_good", FAM_OFFLOAD_TCP_SEG, "outcome", "success"},
    {"timeout_count", FAM_HW_ERRORS, error_type_label, "timeout"},
    {"uncorr_ecc_errors", FAM_HW_ERRORS, error_type_label, "ecc_uncorrectable"},
    {"window_errors", FAM_HW_ERRORS, error_type_label, "window"},
};

static int metric_config_compare(void const *a, void const *b) {
  metric_config_t const *cfg_a = a;
  metric_config_t const *cfg_b = b;

  return strcmp(cfg_a->name, cfg_b->name);
}

/* interface_metrics_t holds the settings of one "Interface" block. Which
 * counters exist is determined on every read, not at configuration time, so
 * that interfaces and counters that appear later are picked up. */
typedef struct interface_metrics {
  char **interfaces;
  size_t interfaces_num;
  ignorelist_t *ignorelist_ethtool;
  ignorelist_t *ignorelist_sysfs;
  bool use_sys_class_net;
} interface_metrics_t;

static interface_metrics_t *interface_metrics;
static size_t interfaces_group_num;

static bool check_oconfig_type_string(const oconfig_item_t *ci) {
  for (int i = 0; i < ci->values_num; i++) {
    if (ci->values[i].type != OCONFIG_TYPE_STRING) {
      WARNING("ethstat plugin: The %s option requires string argument.",
              ci->key);
      return false;
    }
  }
  return true;
}

static bool check_name(const char *src, size_t size) {
  if (src == NULL || size == 0) {
    return INVALID_NAME;
  }

  while ((*src != '\0' && size > 0)) {
    if (!isalnum(*src) && !(*src == '-' || *src == '_')) {
      return INVALID_NAME;
    };
    src++;
    size--;
  }

  if (*src == '\0') {
    return VALID_NAME;
  } else {
    return INVALID_NAME;
  }
}

/* statistics_dir builds the path to the statistics directory of the interface.
 */
static int statistics_dir(char *buffer, size_t buffer_size,
                          char const *interface) {
  int status = ssnprintf(buffer, buffer_size, "%s/class/net/%s/statistics",
                         sys_dir(), interface);
  if (status < 0) {
    return EINVAL;
  } else if ((size_t)status >= buffer_size) {
    return ENOMEM;
  }

  return 0;
}

static void free_interfaces_group(interface_metrics_t *interface_group) {
  if (interface_group == NULL) {
    return;
  }

  for (size_t i = 0; i < interface_group->interfaces_num; i++) {
    sfree(interface_group->interfaces[i]);
  }
  sfree(interface_group->interfaces);
  interface_group->interfaces_num = 0;

  ignorelist_free(interface_group->ignorelist_ethtool);
  interface_group->ignorelist_ethtool = NULL;
  ignorelist_free(interface_group->ignorelist_sysfs);
  interface_group->ignorelist_sysfs = NULL;
}

static int create_new_interfaces_group(const oconfig_item_t *ci,
                                       interface_metrics_t *interface_group) {
  *interface_group = (interface_metrics_t){
      .ignorelist_ethtool = ignorelist_create(/* invert = */ 0),
      .ignorelist_sysfs = ignorelist_create(/* invert = */ 0),
  };
  if (interface_group->ignorelist_ethtool == NULL ||
      interface_group->ignorelist_sysfs == NULL) {
    ERROR("ethstat plugin: can't create ignorelist");
    free_interfaces_group(interface_group);
    return ENOMEM;
  }

  interface_group->interfaces =
      calloc(ci->values_num, sizeof(*interface_group->interfaces));
  if (interface_group->interfaces == NULL) {
    ERROR("ethstat plugin: calloc failed.");
    free_interfaces_group(interface_group);
    return ENOMEM;
  }

  for (int i = 0; i < ci->values_num; i++) {
    char const *name = ci->values[i].value.string;
    interface_group->interfaces[i] = strdup(name);
    if (interface_group->interfaces[i] == NULL) {
      ERROR("ethstat plugin: Failed to allocate interface name.");
      free_interfaces_group(interface_group);
      return ENOMEM;
    }
    interface_group->interfaces_num++;

    INFO("ethstat plugin: Registered interface %s", name);
  }
  interfaces_group_num++;

  return 0;
} /* }}} int create_new_interfaces_group */

/* add_to_ignorelist adds all string values of "ci" to "il". */
static int add_to_ignorelist(ignorelist_t *il, const oconfig_item_t *ci) {
  if (!check_oconfig_type_string(ci)) {
    return EINVAL;
  }

  for (int i = 0; i < ci->values_num; i++) {
    ignorelist_add(il, ci->values[i].value.string);
  }
  return 0;
}

static int ethstat_config(oconfig_item_t *ci) /* {{{ */
{
  int ret;
  for (int i = 0; i < ci->children_num; i++) {
    oconfig_item_t *child = ci->children + i;
    interface_metrics_t *group = NULL;
    if (interfaces_group_num > 0) {
      group = &interface_metrics[interfaces_group_num - 1];
    }

    if (strcasecmp("Interface", child->key) == 0) {
      if (!check_oconfig_type_string(child)) {
        continue;
      }

      interface_metrics_t *tmp =
          realloc(interface_metrics, sizeof(*tmp) * (interfaces_group_num + 1));
      if (tmp == NULL) {
        ERROR("ethstat plugin: realloc failed.");
        return ENOMEM;
      }
      interface_metrics = tmp;

      ret = create_new_interfaces_group(
          child, &interface_metrics[interfaces_group_num]);
      if (ret != 0) {
        ERROR("ethstat plugin: can't read interface config");
        return ret;
      }
    } else if (strcasecmp("EthtoolExcludeMetrics", child->key) == 0) {
      if (group == NULL) {
        ERROR("ethstat plugin: Interface names must appear before adding "
              "EthtoolExcludeMetrics");
        return EINVAL;
      }
      add_to_ignorelist(group->ignorelist_ethtool, child);
    } else if (strcasecmp("UseSysClassNet", child->key) == 0) {
      if (group == NULL) {
        ERROR("ethstat plugin: Interface names must appear before adding "
              "UseSysClassNet");
        return EINVAL;
      }
      ret = cf_util_get_boolean(child, &group->use_sys_class_net);
      if (ret != 0) {
        ERROR("ethstat plugin: Unable to set UseSysClassNet");
        return ret;
      }
    } else if (strcasecmp("SysClassNetExcludeMetrics", child->key) == 0) {
      if (group == NULL) {
        ERROR("ethstat plugin: Interface names must appear before adding "
              "SysClassNetExcludeMetrics");
        return EINVAL;
      }
      add_to_ignorelist(group->ignorelist_sysfs, child);
    } else if ((strcasecmp("Map", child->key) == 0) ||
               (strcasecmp("MappedOnly", child->key) == 0)) {
      WARNING("ethstat plugin: The \"%s\" option has been removed and has no "
              "effect.",
              child->key);
    } else {
      WARNING("ethstat plugin: The config option \"%s\" is unknown.",
              child->key);
    }
  }

  return 0;
} /* }}} */

static int ethstat_submit_value(const char *device, const char *name,
                                counter_t value, char *source,
                                metric_family_t *fams) {
  size_t sz = strlen(name) + 1;
  char metric_name[sz];
  memmove(metric_name, name, sz);

  char const *direction = NULL;
  if (string_trim_prefix(metric_name, "rx_")) {
    direction = "receive";
  } else if (string_trim_prefix(metric_name, "tx_")) {
    direction = "transmit";
  }

  metric_config_t key = {
      .name = metric_name,
  };

  metric_config_t const *cfg =
      bsearch(&key, metrics, STATIC_ARRAY_SIZE(metrics), sizeof(metrics[0]),
              metric_config_compare);
  if (cfg == NULL) {
    WARNING("ethstat plugin: No mapping exists for the \"%s\" metric.", name);
    return ENOENT;
  }

  if (cfg->disabled) {
    return 0;
  }

  if (cfg->family_index == FAM_MULTICAST_PACKETS && direction == NULL) {
    /* Legacy duplicate of rx_multicast */
    return 0;
  }

  metric_family_t *fam = fams + cfg->family_index;

  metric_t m = {
      .value = (value_t){.counter = value},
  };

  /* Metrics in the "hw" namespace use "hw.id" to identify the NIC.
   * Metrics in the "system.network" namespace use "network.interface.name".
   * */
  if (string_has_prefix(fam->name, "hw.")) {
    metric_label_set(&m, "hw.id", device);

    /* Metrics not in the "hw.network" namespace, notably "hw.errors", get
     * the "hw.type=network" label. */
    if (!string_has_prefix(fam->name, "hw.network.")) {
      metric_label_set(&m, "hw.type", "network");
    }
  } else {
    metric_label_set(&m, "network.interface.name", device);
  }

  if (direction != NULL) {
    metric_label_set(&m, "network.io.direction", direction);
  }

  if (cfg->label_name != NULL) {
    metric_label_set(&m, cfg->label_name, cfg->label_value);
  }

  metric_label_set(&m, "collectd.plugin", "ethstat");
  metric_label_set(&m, "collectd.source", source);

  metric_family_metric_append(fam, m);

  metric_reset(&m);

  return 0;
}

/* read_sysfs_metrics reads all counters in the statistics directory of
 * "device" and submits those that are not excluded by "ignorelist". The names
 * of the submitted counters are added to "submitted", so that the same counter
 * is not also submitted from ethtool. */
static int read_sysfs_metrics(char const *device, ignorelist_t *ignorelist,
                              strset_t *submitted, metric_family_t *fams) {
  /* The interface name is used to build a path. */
  if (check_name(device, strlen(device)) != VALID_NAME) {
    ERROR("ethstat plugin: Invalid interface name %s", device);
    return EINVAL;
  }

  char path[PATH_MAX] = {0};
  int status = statistics_dir(path, sizeof(path), device);
  if (status != 0) {
    ERROR("ethstat plugin: Building the path to the statistics directory of "
          "the interface %s failed",
          device);
    return status;
  }

  DIR *dh = opendir(path);
  if (dh == NULL) {
    status = errno;
    ERROR("ethstat plugin: opendir(\"%s\") failed: %s", path, STRERROR(status));
    return status;
  }

  struct dirent *de = NULL;
  while ((de = readdir(dh)) != NULL) {
    if (de->d_type != DT_REG) {
      continue;
    }
    if (check_name(de->d_name, strlen(de->d_name)) != VALID_NAME) {
      continue;
    }
    if (ignorelist_match(ignorelist, de->d_name)) {
      continue;
    }

    char file[PATH_MAX];
    int status = ssnprintf(file, sizeof(file), "%s/%s", path, de->d_name);
    if ((status < 0) || ((size_t)status >= sizeof(file))) {
      WARNING("ethstat plugin: Building the path to the \"%s\" metric failed.",
              de->d_name);
      continue;
    }

    value_t v = {.counter = 0};
    status = parse_value_file(file, &v, METRIC_TYPE_COUNTER);
    if (status != 0) {
      WARNING("ethstat plugin: Reading \"%s\" failed.", file);
      continue;
    }

    status = strset_add(submitted, de->d_name);
    if (status != 0) {
      WARNING("ethstat plugin: strset_add(\"%s\") failed: %s", de->d_name,
              STRERROR(status));
    }

    ethstat_submit_value(device, de->d_name, v.counter, SOURCE_SYSFS, fams);
  }

  closedir(dh);
  return 0;
} /* int read_sysfs_metrics */

/* read_ethtool_metrics reads the driver statistics of "device" using ioctl(2)
 * and submits those that are neither excluded by "ignorelist" nor listed in
 * "exclude". */
static int read_ethtool_metrics(char const *device, ignorelist_t *ignorelist,
                                strset_t const *exclude,
                                metric_family_t *fams) {
  int fd = socket(AF_INET, SOCK_DGRAM, /* protocol = */ 0);
  if (fd < 0) {
    int status = errno;
    ERROR("ethstat plugin: Failed to open control socket: %s",
          STRERROR(status));
    return status;
  }

  struct ethtool_drvinfo drvinfo = {.cmd = ETHTOOL_GDRVINFO};
  struct ifreq req = {.ifr_data = (void *)&drvinfo};
  sstrncpy(req.ifr_name, device, sizeof(req.ifr_name));

  int status = ioctl(fd, SIOCETHTOOL, &req);
  if (status < 0) {
    status = errno;
    close(fd);
    ERROR("ethstat plugin: Failed to get driver information from %s: %s",
          device, STRERROR(status));
    return status;
  }

  size_t n_stats = (size_t)drvinfo.n_stats;
  if (n_stats < 1) {
    close(fd);
    ERROR("ethstat plugin: No stats available for %s", device);
    return ENOENT;
  }

  size_t strings_size =
      sizeof(struct ethtool_gstrings) + (n_stats * ETH_GSTRING_LEN);
  size_t stats_size =
      sizeof(struct ethtool_stats) + (n_stats * sizeof(uint64_t));

  struct ethtool_gstrings *strings = calloc(1, strings_size);
  struct ethtool_stats *stats = calloc(1, stats_size);
  if ((strings == NULL) || (stats == NULL)) {
    close(fd);
    sfree(strings);
    sfree(stats);
    ERROR("ethstat plugin: calloc failed.");
    return ENOMEM;
  }

  strings->cmd = ETHTOOL_GSTRINGS;
  strings->string_set = ETH_SS_STATS;
  strings->len = n_stats;
  req.ifr_data = (void *)strings;
  status = ioctl(fd, SIOCETHTOOL, &req);
  if (status < 0) {
    status = errno;
    close(fd);
    sfree(strings);
    sfree(stats);
    ERROR("ethstat plugin: Cannot get strings from %s: %s", device,
          STRERROR(status));
    return status;
  }

  stats->cmd = ETHTOOL_GSTATS;
  stats->n_stats = n_stats;
  req.ifr_data = (void *)stats;
  status = ioctl(fd, SIOCETHTOOL, &req);
  if (status < 0) {
    status = errno;
    close(fd);
    sfree(strings);
    sfree(stats);
    ERROR("ethstat plugin: Reading statistics from %s failed: %s", device,
          STRERROR(status));
    return status;
  }
  close(fd);

  for (size_t i = 0; i < n_stats; i++) {
    /* The names are not null-terminated if they are ETH_GSTRING_LEN long. */
    char name[ETH_GSTRING_LEN + 1] = {0};
    memcpy(name, &strings->data[i * ETH_GSTRING_LEN], ETH_GSTRING_LEN);

    /* Remove leading spaces in key name */
    char *stat_name = name;
    while (isspace((int)*stat_name)) {
      stat_name++;
    }

    if (ignorelist_match(ignorelist, stat_name)) {
      continue;
    }
    if (strset_contains(exclude, stat_name)) {
      continue;
    }

    ethstat_submit_value(device, stat_name, (counter_t)stats->data[i],
                         SOURCE_ETH, fams);
  }

  sfree(strings);
  sfree(stats);
  return 0;
} /* int read_ethtool_metrics */

/* ethstat_read_interface reads the counters of one interface. Counters that are
 * available from both sources are only submitted from sysfs. */
static void ethstat_read_interface(interface_metrics_t const *group,
                                   char const *device, metric_family_t *fams) {
  strset_t *sysfs_names = strset_create();
  if (sysfs_names == NULL) {
    ERROR("ethstat plugin: strset_create failed.");
    return;
  }

  if (group->use_sys_class_net) {
    read_sysfs_metrics(device, group->ignorelist_sysfs, sysfs_names, fams);
  }

  read_ethtool_metrics(device, group->ignorelist_ethtool, sysfs_names, fams);

  strset_destroy(sysfs_names);
} /* void ethstat_read_interface */

static int ethstat_read(void) {
  if (interfaces_group_num == 0) {
    WARNING("ethstat plugin: No interface added to read");
    return 0;
  }

  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  for (size_t i = 0; i < interfaces_group_num; i++) {
    interface_metrics_t const *group = &interface_metrics[i];
    for (size_t j = 0; j < group->interfaces_num; j++) {
      ethstat_read_interface(group, group->interfaces[j], fams);
    }
  }

  int ret = 0;
  for (size_t i = 0; i < FAM_MAX; i++) {
    int status = plugin_dispatch_metric_family(&fams[i]);
    if (status != 0) {
      ERROR("ethstat plugin: plugin_dispatch_metric_family failed: %s",
            STRERROR(status));
      if (ret == 0)
        ret = status;
    }

    metric_family_metric_reset(&fams[i]);
  }

  return ret;
} /* int ethstat_read */

static int ethstat_shutdown(void) {
  for (size_t i = 0; i < interfaces_group_num; i++) {
    free_interfaces_group(&interface_metrics[i]);
  }
  sfree(interface_metrics);
  interfaces_group_num = 0;

  return 0;
} /* int ethstat_shutdown */

void module_register(void) {
  plugin_register_complex_config("ethstat", ethstat_config);
  plugin_register_read("ethstat", ethstat_read);
  plugin_register_shutdown("ethstat", ethstat_shutdown);
}
