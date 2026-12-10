/**
 * collectd - src/buddyinfo.c
 * Copyright (C) 2019       Asaf Kahlon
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
 *   Asaf Kahlon <asafka7 at gmail.com>
 **/

#include "collectd.h"

#include "plugin.h"
#include "utils/common/common.h"
#include "utils/ignorelist/ignorelist.h"

#if !KERNEL_LINUX
#error "No applicable input method."
#endif

#include <unistd.h>

static const char *config_keys[] = {"Zone"};
static int config_keys_num = STATIC_ARRAY_SIZE(config_keys);

static ignorelist_t *ignorelist;

static int buddyinfo_config(const char *key, const char *value) {
  if (ignorelist == NULL) {
    ignorelist = ignorelist_create(1);
    if (ignorelist == NULL) {
      ERROR("buddyinfo plugin: ignorelist_create failed");
      return -ENOMEM;
    }
  }

  if (strcasecmp(key, "Zone") == 0) {
    if (ignorelist_add(ignorelist, value)) {
      ERROR("buddyinfo plugin: cannot add value to ignorelist");
      return -1;
    }
  } else {
    ERROR("buddyinfo plugin: invalid option: %s", key);
    return -1;
  }

  return 0;
}

/* buddyinfo_parse_line parses one line of /proc/buddyinfo and appends one
 * metric per block size to "fam". Zones matched by "il" are skipped. Lines that
 * don't describe a zone are ignored. "line" is modified. */
static int buddyinfo_parse_line(char *line, long pagesize, ignorelist_t *il,
                                metric_family_t *fam) {
  strstripnewline(line);

  /* Expected format:
   * "Node <num>, zone <name> <count order 0> <count order 1> ..." */
  char *node_start = strstr(line, "Node");
  if (node_start == NULL) {
    return 0;
  }

  char *fields[32];
  int numfields = strsplit(node_start, fields, STATIC_ARRAY_SIZE(fields));
  if (numfields < 5) {
    WARNING("buddyinfo plugin: Line contains %d fields, need at least 5.",
            numfields);
    return EINVAL;
  }

  char *node_name = fields[1];
  string_trim_suffix(node_name, ",");

  char const *zone = fields[3];
  if (ignorelist_match(il, zone) != 0) {
    return 0;
  }

  metric_t m = {0};
  metric_label_set(&m, "system.memory.linux.numa.node", node_name);
  metric_label_set(&m, "system.memory.linux.zone", zone);

  for (int i = 4; i < numfields; i++) {
    value_t v = {0};
    int status = parse_value(fields[i], &v, METRIC_TYPE_UP_DOWN);
    if (status != 0) {
      continue;
    }

    int order = i - 4;
    int64_t block_size = (int64_t)pagesize << order;

    char block_size_str[32];
    ssnprintf(block_size_str, sizeof(block_size_str), "%" PRId64, block_size);

    metric_family_append(fam, "system.memory.linux.buddy.block_size",
                         block_size_str, v, &m);
  }

  metric_reset(&m);
  return 0;
}

static int buddyinfo_read(void) {
  metric_family_t fam = {
      .name = "system.memory.linux.buddy.free",
      .help = "Number of free memory blocks, by block size, as tracked by "
              "the buddy allocator.",
      .unit = "{block}",
      .type = METRIC_TYPE_UP_DOWN,
  };

  long pagesize = sysconf(_SC_PAGESIZE);
  if (pagesize <= 0) {
    ERROR("buddyinfo plugin: sysconf(_SC_PAGESIZE) failed: %s", STRERRNO);
    return -1;
  }

  char proc_buddyinfo[PATH_MAX];
  ssnprintf(proc_buddyinfo, sizeof(proc_buddyinfo), "%s/buddyinfo", proc_dir());
  FILE *fh = fopen(proc_buddyinfo, "r");
  if (fh == NULL) {
    WARNING("buddyinfo plugin: fopen(\"%s\") failed: %s", proc_buddyinfo,
            STRERRNO);
    return -1;
  }

  char buffer[1024];
  while (fgets(buffer, sizeof(buffer), fh) != NULL) {
    buddyinfo_parse_line(buffer, pagesize, ignorelist, &fam);
  }

  fclose(fh);

  int status = plugin_dispatch_metric_family(&fam);
  if (status != 0) {
    ERROR("buddyinfo plugin: plugin_dispatch_metric_family failed: %s",
          STRERROR(status));
  }

  metric_family_metric_reset(&fam);
  return 0;
}

static int buddyinfo_shutdown(void) {
  ignorelist_free(ignorelist);

  return 0;
}

void module_register(void) {

  plugin_register_config("buddyinfo", buddyinfo_config, config_keys,
                         config_keys_num);
  plugin_register_read("buddyinfo", buddyinfo_read);
  plugin_register_shutdown("buddy", buddyinfo_shutdown);
}
