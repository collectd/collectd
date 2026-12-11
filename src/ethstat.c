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
#include "utils/avltree/avltree.h"
#include "utils/common/common.h"
#include "utils/ignorelist/ignorelist.h"
#include "utils_complain.h"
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

struct value_map_s {
  char type[DATA_MAX_NAME_LEN];
  char type_instance[DATA_MAX_NAME_LEN];
};
typedef struct value_map_s value_map_t;

static c_avl_tree_t *value_map;

static bool collect_mapped_only;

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

static int ethstat_add_map(const oconfig_item_t *ci) /* {{{ */
{
  value_map_t *map;
  int status;
  char *key;

  if ((ci->values_num < 2) || (ci->values_num > 3) ||
      (ci->values[0].type != OCONFIG_TYPE_STRING) ||
      (ci->values[1].type != OCONFIG_TYPE_STRING) ||
      ((ci->values_num == 3) && (ci->values[2].type != OCONFIG_TYPE_STRING))) {
    ERROR("ethstat plugin: The %s option requires "
          "two or three string arguments.",
          ci->key);
    return -1;
  }

  key = strdup(ci->values[0].value.string);
  if (key == NULL) {
    ERROR("ethstat plugin: strdup(3) failed.");
    return ENOMEM;
  }

  map = calloc(1, sizeof(*map));
  if (map == NULL) {
    sfree(key);
    ERROR("ethstat plugin: calloc failed.");
    return ENOMEM;
  }

  sstrncpy(map->type, ci->values[1].value.string, sizeof(map->type));
  if (ci->values_num == 3)
    sstrncpy(map->type_instance, ci->values[2].value.string,
             sizeof(map->type_instance));

  if (value_map == NULL) {
    value_map = c_avl_create((int (*)(const void *, const void *))strcmp);
    if (value_map == NULL) {
      sfree(map);
      sfree(key);
      ERROR("ethstat plugin: c_avl_create() failed.");
      return -1;
    }
  }

  status = c_avl_insert(value_map,
                        /* key = */ key,
                        /* value = */ map);
  if (status != 0) {
    if (status > 0)
      ERROR("ethstat plugin: Multiple mappings for \"%s\".", key);
    else
      ERROR("ethstat plugin: c_avl_insert(\"%s\") failed.", key);

    sfree(map);
    sfree(key);
    return -1;
  }

  return 0;
} /* }}} int ethstat_add_map */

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
    } else if (strcasecmp("Map", child->key) == 0) {
      ethstat_add_map(child);
    } else if (strcasecmp("MappedOnly", child->key) == 0) {
      ret = cf_util_get_boolean(child, &collect_mapped_only);
      if (ret != 0) {
        ERROR("ethstat plugin: Unable to set MappedOnly");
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
    } else {
      WARNING("ethstat plugin: The config option \"%s\" is unknown.",
              child->key);
    }
  }

  return 0;
} /* }}} */

static void ethstat_submit_value(const char *device, const char *name,
                                 counter_t value, char *source) {
  static c_complain_t complain_no_map = C_COMPLAIN_INIT_STATIC;
  value_map_t *map = NULL;
  char fam_name[256];
  if (value_map != NULL)
    c_avl_get(value_map, name, (void *)&map);

  /* If the "MappedOnly" option is specified, ignore unmapped values. */
  if (collect_mapped_only && (map == NULL)) {
    if (value_map == NULL)
      c_complain(
          LOG_WARNING, &complain_no_map,
          "ethstat plugin: The \"MappedOnly\" option has been set to true, "
          "but no mapping has been configured. All values will be ignored!");
    return;
  }

  if (map != NULL) {
    ssnprintf(fam_name, sizeof(fam_name), "%s", map->type);
  } else {
    ssnprintf(fam_name, sizeof(fam_name), "%s", name);
  }

  metric_family_t fam = {
      .name = fam_name,
      .type = METRIC_TYPE_COUNTER,
  };

  metric_t m = {
      .family = &fam,
      .value = (value_t){.counter = value},
  };

  metric_label_set(&m, "interface", device);
  metric_label_set(&m, "plugin", "ethstat");
  metric_label_set(&m, "source", source);

  if (map != NULL) {
    metric_label_set(&m, "tag", map->type_instance);
  }

  metric_family_metric_append(&fam, m);
  metric_reset(&m);

  int status = plugin_dispatch_metric_family(&fam);
  if (status != 0) {
    ERROR("ethstat plugin: plugin_dispatch_metric_family failed: %s",
          STRERROR(status));
  }

  metric_family_metric_reset(&fam);
}

static bool string_in_array(char const *s, char **array, size_t array_len) {
  for (size_t i = 0; i < array_len; i++) {
    if (strcmp(s, array[i]) == 0) {
      return true;
    }
  }
  return false;
}

/* read_sysfs_metrics reads all counters in the statistics directory of
 * "device" and submits those that are not excluded by "ignorelist". The names
 * of the submitted counters are appended to "ret_names", so that the same
 * counter is not also submitted from ethtool. */
static int read_sysfs_metrics(char const *device, ignorelist_t *ignorelist,
                              char ***ret_names, size_t *ret_names_num) {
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

    char file[PATH_MAX] = {0};
    status = ssnprintf(file, sizeof(file), "%s/%s", path, de->d_name);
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

    status = strarray_add(ret_names, ret_names_num, de->d_name);
    if (status != 0) {
      WARNING("ethstat plugin: strarray_add(\"%s\") failed: %s", de->d_name,
              STRERROR(status));
    }

    ethstat_submit_value(device, de->d_name, v.counter, SOURCE_SYSFS);
  }

  closedir(dh);
  return 0;
} /* int read_sysfs_metrics */

/* read_ethtool_metrics reads the driver statistics of "device" using ioctl(2)
 * and submits those that are neither excluded by "ignorelist" nor listed in
 * "exclude". */
static int read_ethtool_metrics(char const *device, ignorelist_t *ignorelist,
                                char **exclude, size_t exclude_num) {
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
    if (string_in_array(stat_name, exclude, exclude_num)) {
      continue;
    }

    ethstat_submit_value(device, stat_name, (counter_t)stats->data[i],
                         SOURCE_ETH);
  }

  sfree(strings);
  sfree(stats);
  return 0;
} /* int read_ethtool_metrics */

/* ethstat_read_interface reads the counters of one interface. Counters that are
 * available from both sources are only submitted from sysfs. */
static void ethstat_read_interface(interface_metrics_t const *group,
                                   char const *device) {
  char **sysfs_names = NULL;
  size_t sysfs_names_num = 0;

  if (group->use_sys_class_net) {
    read_sysfs_metrics(device, group->ignorelist_sysfs, &sysfs_names,
                       &sysfs_names_num);
  }

  read_ethtool_metrics(device, group->ignorelist_ethtool, sysfs_names,
                       sysfs_names_num);

  strarray_free(sysfs_names, sysfs_names_num);
} /* void ethstat_read_interface */

static int ethstat_read(void) {
  if (interfaces_group_num == 0) {
    WARNING("ethstat plugin: No interface added to read");
    return 0;
  }

  for (size_t i = 0; i < interfaces_group_num; i++) {
    interface_metrics_t const *group = &interface_metrics[i];
    for (size_t j = 0; j < group->interfaces_num; j++) {
      ethstat_read_interface(group, group->interfaces[j]);
    }
  }
  return 0;
} /* int ethstat_read */

static int ethstat_shutdown(void) {
  void *key = NULL;
  void *value = NULL;

  if (value_map != NULL) {
    while (c_avl_pick(value_map, &key, &value) == 0) {
      sfree(key);
      sfree(value);
    }
    c_avl_destroy(value_map);
    value_map = NULL;
  }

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
