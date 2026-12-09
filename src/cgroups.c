/**
 * collectd - src/cgroups.c
 * Copyright (C) 2011  Michael Stapelberg
 * Copyright (C) 2013  Florian Forster
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; only version 2 of the license is applicable.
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
 *   Michael Stapelberg <michael at stapelberg.de>
 *   Florian Forster <octo at collectd.org>
 **/

#include "collectd.h"

#include "plugin.h"
#include "utils/common/common.h"
#include "utils/ignorelist/ignorelist.h"
#include "utils/mount/mount.h"

static char const *config_keys[] = {"CGroup", "IgnoreSelected"};
static int config_keys_num = STATIC_ARRAY_SIZE(config_keys);

static ignorelist_t *il_cgroup;

/* Number of clock ticks (USER_HZ) per second. */
static double clock_ticks;

/*
 * This callback reads the user/system CPU time for each cgroup.
 */
static int read_cpuacct_procs(const char *dirname, char const *cgroup_name,
                              void *user_data) {
  metric_family_t *fam = user_data;

  char abs_path[PATH_MAX];
  struct stat statbuf;
  char buf[1024];
  int status;

  FILE *fh;

  if (ignorelist_match(il_cgroup, cgroup_name))
    return 0;

  snprintf(abs_path, sizeof(abs_path), "%s/%s", dirname, cgroup_name);

  status = lstat(abs_path, &statbuf);
  if (status != 0) {
    ERROR("cgroups plugin: stat (\"%s\") failed.", abs_path);
    return -1;
  }

  /* We are only interested in directories, so skip everything else. */
  if (!S_ISDIR(statbuf.st_mode))
    return 0;

  snprintf(abs_path, sizeof(abs_path), "%s/%s/cpuacct.stat", dirname,
           cgroup_name);
  fh = fopen(abs_path, "r");
  if (fh == NULL) {
    ERROR("cgroups plugin: fopen (\"%s\") failed: %s", abs_path, STRERRNO);
    return -1;
  }

  while (fgets(buf, sizeof(buf), fh) != NULL) {
    strstripnewline(buf);

    /* Expected format:
     *
     *   user: 12345
     *   system: 23456
     *
     * Or:
     *
     *   user 12345
     *   system 23456
     */
    char *fields[4] = {0};
    int numfields = strsplit(buf, fields, STATIC_ARRAY_SIZE(fields));
    if (numfields != 2)
      continue;

    char *cpu_mode = fields[0];
    size_t cpu_mode_len = strlen(cpu_mode);
    if (cpu_mode_len < 2)
      continue;

    /* Strip colon off the first column, if found */
    if (cpu_mode[cpu_mode_len - 1] == ':')
      cpu_mode[cpu_mode_len - 1] = '\0';

    metric_t m = {0};

    metric_label_set(&m, "cgroup.name", cgroup_name);
    metric_label_set(&m, "cpu.mode", cpu_mode);

    int status = parse_value(fields[1], &m.value, METRIC_TYPE_COUNTER_FP);
    if (status != 0)
      continue;

    /* cpuacct.stat reports times in USER_HZ, i.e. clock ticks. */
    m.value.counter_fp = m.value.counter_fp / clock_ticks;

    metric_family_metric_append(fam, m);

    metric_reset(&m);
  }

  fclose(fh);
  return 0;
} /* int read_cpuacct_procs */

/*
 * Gets called for every file/folder in /sys/fs/cgroup/cpu,cpuacct (or
 * wherever cpuacct is mounted on the system). Calls walk_directory with the
 * read_cpuacct_procs callback on every folder it finds, such as "system".
 */
static int read_cpuacct_root(const char *dirname, const char *filename,
                             void *user_data) {
  char abs_path[PATH_MAX];
  struct stat statbuf;
  int status;

  snprintf(abs_path, sizeof(abs_path), "%s/%s", dirname, filename);

  status = lstat(abs_path, &statbuf);
  if (status != 0) {
    ERROR("cgroups plugin: stat (%s) failed.", abs_path);
    return -1;
  }

  if (S_ISDIR(statbuf.st_mode)) {
    status = walk_directory(abs_path, read_cpuacct_procs, user_data,
                            /* include_hidden = */ 0);
    return status;
  }

  return 0;
}

static int cgroups_init(void) {
  if (il_cgroup == NULL)
    il_cgroup = ignorelist_create(1);

  if (clock_ticks == 0) {
    long ticks = sysconf(_SC_CLK_TCK);
    if (ticks <= 0) {
      ERROR("cgroups plugin: sysconf(_SC_CLK_TCK) failed.");
      return -1;
    }
    clock_ticks = (double)ticks;
  }

  return 0;
}

static int cgroups_config(const char *key, const char *value) {
  cgroups_init();

  if (strcasecmp(key, "CGroup") == 0) {
    if (ignorelist_add(il_cgroup, value))
      return 1;
    return 0;
  } else if (strcasecmp(key, "IgnoreSelected") == 0) {
    if (IS_TRUE(value))
      ignorelist_set_invert(il_cgroup, 0);
    else
      ignorelist_set_invert(il_cgroup, 1);
    return 0;
  }

  return -1;
}

static int cgroups_read(void) {
  cu_mount_t *mnt_list = NULL;
  bool cgroup_found = false;
  metric_family_t fam = {
      .name = "container.cpu.time",
      .help =
          "Total CPU time consumed by the tasks in a cgroup, broken down by "
          "user and system time.",
      .unit = "s",
      .type = METRIC_TYPE_COUNTER_FP,
  };

  if (cu_mount_getlist(&mnt_list) == NULL) {
    ERROR("cgroups plugin: cu_mount_getlist failed.");
    return -1;
  }

  for (cu_mount_t *mnt_ptr = mnt_list; mnt_ptr != NULL;
       mnt_ptr = mnt_ptr->next) {
    /* Find the cgroup mountpoint which contains the cpuacct
     * controller. */
    if ((strcmp(mnt_ptr->type, "cgroup") != 0) ||
        !cu_mount_checkoption(mnt_ptr->options, "cpuacct", /* full = */ 1))
      continue;

    walk_directory(mnt_ptr->dir, read_cpuacct_root, &fam,
                   /* include_hidden = */ 0);
    cgroup_found = true;
    /* It doesn't make sense to check other cpuacct mount-points
     * (if any), they contain the same data. */
    break;
  }

  cu_mount_freelist(mnt_list);

  if (!cgroup_found) {
    WARNING("cgroups plugin: Unable to find cgroup "
            "mount-point with the \"cpuacct\" option.");
    return -1;
  }

  if (fam.metric.num == 0)
    return 0;

  int status = plugin_dispatch_metric_family(&fam);
  metric_family_metric_reset(&fam);
  if (status != 0) {
    ERROR("cgroups plugin: plugin_dispatch_metric_family failed: %s",
          STRERROR(status));
    return status;
  }

  return 0;
} /* int cgroup_read */

void module_register(void) {
  plugin_register_config("cgroups", cgroups_config, config_keys,
                         config_keys_num);
  plugin_register_init("cgroups", cgroups_init);
  plugin_register_read("cgroups", cgroups_read);
} /* void module_register */
