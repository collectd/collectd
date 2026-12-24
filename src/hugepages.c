/*-
 * collectd - src/hugepages.c
 * MIT License
 *
 * Copyright(c) 2016 Intel Corporation. All rights reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 *
 * Authors:
 *   Jaroslav Safka <jaroslavx.safka@intel.com>
 *   Kim-Marie Jones <kim-marie.jones@intel.com>
 *   Florian Forster <octo at collectd.org>
 */

#include "collectd.h"

#include "plugin.h" /* plugin_register_*, plugin_dispatch_metric_family */
#include "utils/common/common.h" /* auxiliary functions */

static const char g_plugin_name[] = "hugepages";

static bool g_flag_rpt_numa = true;
static bool g_flag_rpt_mm = true;

static bool g_report_pages = true;
static bool g_report_bytes;
static bool g_report_utilization;

static char const *const label_node = "system.memory.linux.numa.node";
static char const *const label_page_size =
    "system.memory.linux.hugepages.page_size";
static char const *const label_state = "system.memory.linux.hugepages.state";

enum {
  FAM_USAGE,
  FAM_SURPLUS,
  FAM_BYTES,
  FAM_UTILIZATION,
  FAM_MAX,
};

static metric_family_t const fams_template[FAM_MAX] = {
    [FAM_USAGE] =
        {
            .name = "system.memory.linux.hugepages.usage",
            .help = "Number of hugepages in use by state.",
            .unit = "{page}",
            .type = METRIC_TYPE_UP_DOWN,
        },
    [FAM_SURPLUS] =
        {
            .name = "system.memory.linux.hugepages.surplus",
            .help = "Number of surplus hugepages.",
            .unit = "{page}",
            .type = METRIC_TYPE_UP_DOWN,
        },
    [FAM_BYTES] =
        {
            .name = "system.memory.linux.hugepages.memory.usage",
            .help = "Memory in hugepages by state.",
            .unit = "By",
            .type = METRIC_TYPE_UP_DOWN,
        },
    [FAM_UTILIZATION] =
        {
            .name = "system.memory.linux.hugepages.utilization",
            .help = "Fraction of hugepages in use by state.",
            .unit = "1",
            .type = METRIC_TYPE_GAUGE,
        },
};

/* Page counts of one "hugepages-<size>kB" directory; -1 means unavailable. */
struct entry_info {
  int64_t nr;
  int64_t surplus;
  int64_t free;
};

static int hp_config(oconfig_item_t *ci) {
  for (int i = 0; i < ci->children_num; i++) {
    oconfig_item_t *child = ci->children + i;
    if (strcasecmp("ReportPerNodeHP", child->key) == 0)
      cf_util_get_boolean(child, &g_flag_rpt_numa);
    else if (strcasecmp("ReportRootHP", child->key) == 0)
      cf_util_get_boolean(child, &g_flag_rpt_mm);
    /* "ValuesPages", "ValuesBytes" and "ValuesPercentage" are accepted for
     * compatibility with the v5 version of the plugin. */
    else if (strcasecmp("ReportPages", child->key) == 0 ||
             strcasecmp("ValuesPages", child->key) == 0)
      cf_util_get_boolean(child, &g_report_pages);
    else if (strcasecmp("ReportBytes", child->key) == 0 ||
             strcasecmp("ValuesBytes", child->key) == 0)
      cf_util_get_boolean(child, &g_report_bytes);
    else if (strcasecmp("ReportUtilization", child->key) == 0 ||
             strcasecmp("ValuesPercentage", child->key) == 0)
      cf_util_get_boolean(child, &g_report_utilization);
    else
      ERROR("%s: Invalid configuration option: \"%s\".", g_plugin_name,
            child->key);
  }

  return 0;
}

/* hp_append adds the metrics for one page size to "fams". "node" is the NUMA
 * node number, or NULL for the system-wide counters. */
static void hp_append(metric_family_t *fams, char const *node,
                      int64_t page_size, struct entry_info info) {
  metric_t m = {0};
  if (node != NULL) {
    metric_label_set(&m, label_node, node);
  }

  char page_size_str[32];
  ssnprintf(page_size_str, sizeof(page_size_str), "%" PRId64, page_size);
  metric_label_set(&m, label_page_size, page_size_str);

  if (g_report_pages && info.surplus >= 0) {
    metric_family_metric_append(&fams[FAM_SURPLUS],
                                (metric_t){
                                    .label = m.label,
                                    .value.up_down = info.surplus,
                                });
  }

  if (info.nr < 0 || info.free < 0) {
    metric_reset(&m);
    return;
  }

  struct {
    char const *state;
    int64_t pages;
  } states[] = {
      {"used", info.nr - info.free},
      {"free", info.free},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(states); i++) {
    if (g_report_pages) {
      metric_family_append(&fams[FAM_USAGE], label_state, states[i].state,
                           (value_t){.up_down = states[i].pages}, &m);
    }
    if (g_report_bytes) {
      metric_family_append(&fams[FAM_BYTES], label_state, states[i].state,
                           (value_t){.up_down = states[i].pages * page_size},
                           &m);
    }
    if (g_report_utilization && info.nr > 0) {
      gauge_t ratio = (gauge_t)states[i].pages / (gauge_t)info.nr;
      metric_family_append(&fams[FAM_UTILIZATION], label_state, states[i].state,
                           (value_t){.gauge = ratio}, &m);
    }
  }

  metric_reset(&m);
}

static int read_hugepage_entry(const char *path, const char *entry,
                               void *e_info) {
  struct entry_info *info = e_info;

  /* Only open the files we need; some others, e.g. "demote", are write-only. */
  int64_t *value = NULL;
  if (strcmp(entry, "nr_hugepages") == 0) {
    value = &info->nr;
  } else if (strcmp(entry, "surplus_hugepages") == 0) {
    value = &info->surplus;
  } else if (strcmp(entry, "free_hugepages") == 0) {
    value = &info->free;
  } else {
    return 0;
  }

  char path2[PATH_MAX];
  ssnprintf(path2, sizeof(path2), "%s/%s", path, entry);

  FILE *fh = fopen(path2, "rt");
  if (fh == NULL) {
    ERROR("%s: cannot open %s", g_plugin_name, path2);
    return -1;
  }

  if (fscanf(fh, "%" SCNd64, value) != 1) {
    ERROR("%s: cannot parse file %s", g_plugin_name, path2);
    fclose(fh);
    return -1;
  }
  fclose(fh);

  return 0;
}

static int read_syshugepages(metric_family_t *fams, const char *path,
                             const char *node) {
  static const char hugepages_dir[] = "hugepages-";
  DIR *dir;
  struct dirent *result;
  char path2[PATH_MAX];

  dir = opendir(path);
  if (dir == NULL) {
    ERROR("%s: cannot open directory %s", g_plugin_name, path);
    return -1;
  }

  /* read "hugepages-XXXXXkB" entries */
  while ((result = readdir(dir)) != NULL) {
    if (strncmp(result->d_name, hugepages_dir, sizeof(hugepages_dir) - 1)) {
      /* not node dir */
      errno = 0;
      continue;
    }

    long page_size = strtol(result->d_name + strlen(hugepages_dir),
                            /* endptr = */ NULL, /* base = */ 10);
    if (errno != 0) {
      ERROR("%s: failed to determine page size from directory name \"%s\": %s",
            g_plugin_name, result->d_name, STRERRNO);
      continue;
    }

    /* /sys/devices/system/node/node?/hugepages/ */
    snprintf(path2, sizeof(path2), "%s/%s", path, result->d_name);

    struct entry_info info = {.nr = -1, .surplus = -1, .free = -1};
    walk_directory(path2, read_hugepage_entry, &info, /* opts = */ 0);
    hp_append(fams, node, (int64_t)page_size * 1024, info);
    errno = 0;
  }

  /* Check if NULL return from readdir() was an error */
  if (errno != 0) {
    ERROR("%s: readdir failed", g_plugin_name);
    closedir(dir);
    return -1;
  }

  closedir(dir);
  return 0;
}

static int read_nodes(metric_family_t *fams) {
  static const char node_string[] = "node";
  DIR *dir;
  struct dirent *result;

  char sys_devices_system_node[PATH_MAX] = {0};
  ssnprintf(sys_devices_system_node, sizeof(sys_devices_system_node),
            "%s/devices/system/node", sys_dir());

  dir = opendir(sys_devices_system_node);
  if (dir == NULL) {
    ERROR("%s: cannot open directory %s", g_plugin_name,
          sys_devices_system_node);
    return -1;
  }

  while ((result = readdir(dir)) != NULL) {
    if (strncmp(result->d_name, node_string, sizeof(node_string) - 1)) {
      /* not node dir */
      errno = 0;
      continue;
    }

    char path[PATH_MAX] = {0};
    int status = ssnprintf(path, sizeof(path), "%s/%s/hugepages",
                           sys_devices_system_node, result->d_name);
    if (status < 0 || (size_t)status >= sizeof(path)) {
      WARNING("%s plugin: Failed to build path to node %s", g_plugin_name,
              result->d_name);
      continue;
    }

    read_syshugepages(fams, path, result->d_name + strlen(node_string));
    errno = 0;
  }

  /* Check if NULL return from readdir() was an error */
  if (errno != 0) {
    ERROR("%s: readdir failed", g_plugin_name);
    closedir(dir);
    return -1;
  }

  closedir(dir);
  return 0;
}

static int huge_read(void) {
  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  int status = 0;
  if (g_flag_rpt_mm) {
    char sys_kernel_mm_hugepages[PATH_MAX] = {0};
    ssnprintf(sys_kernel_mm_hugepages, sizeof(sys_kernel_mm_hugepages),
              "%s/kernel/mm/hugepages", sys_dir());

    status = read_syshugepages(fams, sys_kernel_mm_hugepages, NULL);
  }
  if (status == 0 && g_flag_rpt_numa) {
    status = read_nodes(fams);
  }

  for (size_t i = 0; i < FAM_MAX; i++) {
    int err = plugin_dispatch_metric_family(&fams[i]);
    if (err != 0) {
      ERROR("%s: plugin_dispatch_metric_family failed: %s", g_plugin_name,
            STRERROR(err));
      status = -1;
    }
    metric_family_metric_reset(&fams[i]);
  }

  return status == 0 ? 0 : -1;
}

void module_register(void) {
  plugin_register_complex_config(g_plugin_name, hp_config);
  plugin_register_read(g_plugin_name, huge_read);
}
