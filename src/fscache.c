/**
 * collectd - src/fscache.c
 * Copyright (C) 2009 Edward "Koko" Konetzko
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
 *   Edward "Koko" Konetzko <konetzed at quixoticagony.com>
 **/

#include "collectd.h"

#include "plugin.h"
#include "utils/common/common.h"

#if !KERNEL_LINUX
#error "This module only supports the Linux implementation of fscache"
#endif

#define BUFSIZE 1024

/*
 * /proc/fs/fscache/stats consists of lines of the form
 *
 *   Acquire: n=2 nul=0 noc=0 ok=2 nbf=0 oom=0
 *
 * The meaning of the fields is described in
 * Documentation/filesystems/caching/fscache.rst of the Linux kernel. The set of
 * lines and fields differs between kernel versions. Most fields are event
 * counters; the exceptions, which count objects that currently exist, are
 * listed in "gauges" below and the "CacheOp" lines.
 */

enum {
  FAM_EVENTS,
  FAM_COOKIES,
  FAM_COOKIES_LRU,
  FAM_VOLUMES,
  FAM_OPERATIONS,
  FAM_REQUESTS,
  FAM_BVECQ,
  FAM_MAX,
};

static metric_family_t const fams_template[FAM_MAX] = {
    [FAM_EVENTS] =
        {
            .name = "system.fscache.linux.events",
            .help = "Events counted by FS-Cache.",
            .unit = "{event}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_COOKIES] =
        {
            .name = "system.fscache.linux.cookie.count",
            .help = "Number of data storage cookies.",
            .unit = "{cookie}",
            .type = METRIC_TYPE_UP_DOWN,
        },
    [FAM_COOKIES_LRU] =
        {
            .name = "system.fscache.linux.cookie.lru.count",
            .help = "Number of cookies on the LRU list.",
            .unit = "{cookie}",
            .type = METRIC_TYPE_UP_DOWN,
        },
    [FAM_VOLUMES] =
        {
            .name = "system.fscache.linux.volume.count",
            .help = "Number of volume cookies.",
            .unit = "{volume}",
            .type = METRIC_TYPE_UP_DOWN,
        },
    [FAM_OPERATIONS] =
        {
            .name = "system.fscache.linux.operation.active",
            .help = "Number of cache backend operations in progress.",
            .unit = "{operation}",
            .type = METRIC_TYPE_UP_DOWN,
        },
    [FAM_REQUESTS] =
        {
            .name = "system.fscache.linux.netfs.request.count",
            .help = "Number of netfs I/O requests and subrequests.",
            .unit = "{request}",
            .type = METRIC_TYPE_UP_DOWN,
        },
    [FAM_BVECQ] =
        {
            .name = "system.fscache.linux.netfs.bvecq.count",
            .help = "Number of allocated netfs buffer vector queue segments.",
            .unit = "{segment}",
            .type = METRIC_TYPE_UP_DOWN,
        },
};

static char const *const section_label = "system.fscache.linux.section";
static char const *const event_label = "system.fscache.linux.event";
static char const *const operation_label = "system.fscache.linux.operation";
static char const *const request_label =
    "system.fscache.linux.netfs.request.type";

typedef struct {
  char const *section;
  char const *field;
  int family;
  char const *request_type;
} fscache_gauge_t;

static fscache_gauge_t const gauges[] = {
    {"Cookies", "n", FAM_COOKIES},
    {"Cookies", "v", FAM_VOLUMES},
    {"LRU", "n", FAM_COOKIES_LRU},
    {"Objs", "bq", FAM_BVECQ},
    {"Objs", "rr", FAM_REQUESTS, "request"},
    {"Objs", "sr", FAM_REQUESTS, "subrequest"},
    {"RdHelp", "rr", FAM_REQUESTS, "request"},
    {"RdHelp", "sr", FAM_REQUESTS, "subrequest"},
};

static void fscache_append(metric_family_t *fams, char const *section,
                           char const *field, int64_t value) {
  if (strcmp("CacheOp", section) == 0) {
    metric_family_append(&fams[FAM_OPERATIONS], operation_label, field,
                         (value_t){.up_down = value}, NULL);
    return;
  }

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(gauges); i++) {
    if (strcmp(gauges[i].section, section) != 0 ||
        strcmp(gauges[i].field, field) != 0)
      continue;

    metric_t m = {.value.up_down = value};
    if (gauges[i].request_type != NULL)
      metric_label_set(&m, request_label, gauges[i].request_type);
    metric_family_metric_append(&fams[gauges[i].family], m);
    metric_reset(&m);
    return;
  }

  // "LRU: at=" is the time until the LRU timer expires, in jiffies.
  if (strcmp("LRU", section) == 0 && strcmp("at", field) == 0)
    return;

  metric_t m = {0};
  metric_label_set(&m, section_label, section);
  metric_family_append(&fams[FAM_EVENTS], event_label, field,
                       (value_t){.counter = (uint64_t)value}, &m);
  metric_reset(&m);
}

/* fscache_parse_line appends the fields of one line of the statistics file to
 * "fams". The line is modified in the process. */
static void fscache_parse_line(metric_family_t *fams, char *line) {
  char *colon = strchr(line, ':');
  if (colon == NULL)
    return;
  *colon = 0;

  // Remove the padding between the section name and the colon.
  for (size_t len = strlen(line); len > 0 && isspace((int)line[len - 1]); len--)
    line[len - 1] = 0;

  char *fields[32];
  int fields_num = strsplit(colon + 1, fields, STATIC_ARRAY_SIZE(fields));

  for (int i = 0; i < fields_num; i++) {
    char *value_str = strchr(fields[i], '=');
    if (value_str == NULL)
      continue;
    *value_str = 0;
    value_str++;

    // Skips values which are not a single integer, e.g. "bqs=4,4".
    char *endptr = NULL;
    int64_t value = (int64_t)strtoll(value_str, &endptr, 10);
    if (endptr == value_str || *endptr != 0)
      continue;

    fscache_append(fams, line, fields[i], value);
  }
}

static int fscache_read(void) {
  char path[PATH_MAX] = {0};
  ssnprintf(path, sizeof(path), "%s/fs/fscache/stats", proc_dir());

  FILE *fh = fopen(path, "r");
  if (fh == NULL) {
    ERROR("fscache plugin: fopen(\"%s\") failed: %s", path, STRERRNO);
    return -1;
  }

  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  char line[BUFSIZE];
  while (fgets(line, sizeof(line), fh) != NULL)
    fscache_parse_line(fams, line);

  fclose(fh);

  int ret = 0;
  for (size_t i = 0; i < FAM_MAX; i++) {
    int status = plugin_dispatch_metric_family(&fams[i]);
    if (status != 0) {
      ERROR("fscache plugin: plugin_dispatch_metric_family failed: %s",
            STRERROR(status));
      ret = status;
    }
    metric_family_metric_reset(&fams[i]);
  }

  return ret;
}

void module_register(void) {
  plugin_register_read("fscache", fscache_read);
} /* void module_register */
