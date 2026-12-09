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

/*******************************************************************************
 * cgroups v1
 ******************************************************************************/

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

    int status = parse_value(fields[1], &m.value, METRIC_TYPE_COUNTER_FP);
    if (status != 0)
      continue;

    /* cpuacct.stat reports times in USER_HZ, i.e. clock ticks. */
    m.value.counter_fp = m.value.counter_fp / clock_ticks;

    metric_label_set(&m, "cgroup.name", cgroup_name);
    metric_label_set(&m, "cpu.mode", cpu_mode);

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
    status =
        walk_directory(abs_path, read_cpuacct_procs, user_data, /* opts = */ 0);
    return status;
  }

  return 0;
}

static int cgroups_read_v1(metric_family_t *fam, const char *mnt) {
  int status = walk_directory(mnt, read_cpuacct_root, fam, /* opts = */ 0);
  if (status != 0) {
    ERROR("cgroups plugin: walk_directory(\"%s\") failed", mnt);
    return status;
  }

  return 0;
}

/*******************************************************************************
 * cgroups v2
 ******************************************************************************/

typedef struct {
  /* Path of the cgroups v2 mount point, usually "/sys/fs/cgroup". */
  char const *path_prefix;
  metric_family_t *fam_cpu;
  metric_family_t *fam_mem_usage;
} cgroups_v2_ctx_t;

static char const *cgroups_v2_name(char const *cgroup_path) {
  char const *name = strrchr(cgroup_path, '/');
  if (name == NULL) {
    return cgroup_path;
  }

  return name + 1;
}

static int cgroups_v2_memory(cgroups_v2_ctx_t *ctx, char const *cgroup_path,
                             char const *path) {
  metric_t m = {0};

  int status = parse_value_file(path, &m.value, ctx->fam_mem_usage->type);
  if (status != 0) {
    DEBUG("cgroups plugin: Failed to parse \"%s\": %s", path, STRERROR(status));
    return status;
  }

  metric_label_set(&m, "cgroup.path", cgroup_path);
  metric_label_set(&m, "cgroup.name", cgroups_v2_name(cgroup_path));

  metric_family_metric_append(ctx->fam_mem_usage, m);

  metric_reset(&m);

  return 0;
}

static int cgroups_v2_cpu_stat(cgroups_v2_ctx_t *ctx, char const *cgroup_path,
                               char const *path) {
  FILE *fh = fopen(path, "r");
  if (fh == NULL) {
    int status = errno;
    if (status == ENOENT) {
      return 0;
    }

    ERROR("cgroups plugin: fopen(\"%s\") failed: %s", path, STRERROR(status));
    return status;
  }

  char buf[1024];
  while (fgets(buf, sizeof(buf), fh) != NULL) {
    strstripnewline(buf);

    char *fields[4] = {0};
    int numfields = strsplit(buf, fields, STATIC_ARRAY_SIZE(fields));
    if (numfields != 2)
      continue;

    char *cpu_mode = fields[0];
    if (!string_trim_suffix(cpu_mode, "_usec")) {
      continue;
    }

    /* "cpu.stat" includes lines that are not actually "used" CPU, such as
     * "throttled_usec". Only report "user" and "system". */
    if (strcmp(cpu_mode, "user") != 0 && strcmp(cpu_mode, "system") != 0) {
      continue;
    }

    metric_t m = {0};

    int status = parse_value(fields[1], &m.value, ctx->fam_cpu->type);
    if (status != 0) {
      DEBUG("cgroups plugin: Failed to parse \"%s\": %s", fields[1],
            STRERROR(status));
      continue;
    }

    /* Convert usec to s. */
    m.value.counter_fp = m.value.counter_fp / 1e6;

    metric_label_set(&m, "cgroup.path", cgroup_path);
    metric_label_set(&m, "cgroup.name", cgroups_v2_name(cgroup_path));
    metric_label_set(&m, "cpu.mode", cpu_mode);

    metric_family_metric_append(ctx->fam_cpu, m);

    metric_reset(&m);
  }

  fclose(fh);
  return 0;
}

static int cgroups_v2_callback(const char *dirname, const char *filename,
                               void *user_data) {
  cgroups_v2_ctx_t *ctx = user_data;
  if (ctx == NULL) {
    return EINVAL;
  }

  /* Calling `ignorelist_match` per file can be expensive.
   * Do the cheaper file name checks first. */
  if (strcmp(filename, "cpu.stat") != 0 &&
      strcmp(filename, "memory.current") != 0) {
    return 0;
  }

  char const *cgroup_path = string_trim_prefix(dirname, ctx->path_prefix);
  if (cgroup_path == dirname) {
    /* dirname doesn't have the prefix. */
    return 0;
  }

  if (strcmp(cgroup_path, "") == 0) {
    /* Skip the root cgroup. */
    return 0;
  }

  if (ignorelist_match(il_cgroup, cgroup_path)) {
    return 0;
  }

  char path[PATH_MAX];
  int status = ssnprintf(path, sizeof(path), "%s/%s", dirname, filename);
  if (status < 0 || (size_t)status >= sizeof(path)) {
    ERROR("cgroups plugin: Constructing path failed: %d", status);
    return ENAMETOOLONG;
  }

  if (strcmp(filename, "cpu.stat") == 0) {
    return cgroups_v2_cpu_stat(ctx, cgroup_path, path);
  } else if (strcmp(filename, "memory.current") == 0) {
    return cgroups_v2_memory(ctx, cgroup_path, path);
  }

  return 0;
}

static int cgroups_read_v2(cgroups_v2_ctx_t *ctx, char const *mnt) {
  int status = walk_directory(mnt, cgroups_v2_callback, ctx,
                              /* opts = */ WALK_DIR_RECURSIVELY);
  if (status != 0) {
    ERROR("cgroups plugin: walk_directory(\"%s\") failed", mnt);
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
  metric_family_t fam_cpu = {
      .name = "container.cpu.time",
      .help =
          "Total CPU time consumed by the tasks in a cgroup, broken down by "
          "user and system time.",
      .unit = "s",
      .type = METRIC_TYPE_COUNTER_FP,
  };

  metric_family_t fam_mem_usage = {
      .name = "container.memory.usage",
      .help = "Current memory usage of the cgroup, including all memory "
              "regardless of when it was accessed.",
      .unit = "By",
      .type = METRIC_TYPE_UP_DOWN,
  };

  cu_mount_t *mnt_list = NULL;
  if (cu_mount_getlist(&mnt_list) == NULL) {
    ERROR("cgroups plugin: cu_mount_getlist failed.");
    return -1;
  }

  /* cgroup_v1_found is used to ensure only one cgroup v1 mount point is read.
   * It doesn't make sense to check multiple cpuacct mount-points, they each
   * contain the same data. */
  bool cgroup_v1_found = false;
  int cgroup_v2_found = 0;

  for (cu_mount_t *mnt = mnt_list; mnt != NULL; mnt = mnt->next) {
    if (!cgroup_v1_found && (strcmp(mnt->type, "cgroup") == 0) &&
        cu_mount_checkoption(mnt->options, "cpuacct", /* full = */ 1)) {
      int status = cgroups_read_v1(&fam_cpu, mnt->dir);
      if (status != 0) {
        /* Already logged. */
        continue;
      }

      cgroup_v1_found = true;
    } else if (strcmp(mnt->type, "cgroup2") == 0) {
      cgroup_v2_found++;

      cgroups_v2_ctx_t ctx = {
          .path_prefix = mnt->dir,
          .fam_cpu = &fam_cpu,
          .fam_mem_usage = &fam_mem_usage,
      };

      int status = cgroups_read_v2(&ctx, mnt->dir);
      if (status != 0) {
        /* Already logged. */
        continue;
      }
    }
  }

  cu_mount_freelist(mnt_list);

  if (!cgroup_v1_found && cgroup_v2_found == 0) {
    WARNING(
        "cgroups plugin: Unable to find cgroup mount-point: neither a v1 mount "
        "point with the \"cpuacct\" option, nor a v2 mount point were found.");
    return ENOENT;
  }

  int ret = 0;

  int status = plugin_dispatch_metric_family(&fam_cpu);
  if (status != 0) {
    ERROR("cgroups plugin: plugin_dispatch_metric_family failed: %s",
          STRERROR(status));
    ret = status;
  }

  status = plugin_dispatch_metric_family(&fam_mem_usage);
  if (status != 0) {
    ERROR("cgroups plugin: plugin_dispatch_metric_family failed: %s",
          STRERROR(status));
    ret = status;
  }

  metric_family_metric_reset(&fam_cpu);
  metric_family_metric_reset(&fam_mem_usage);

  return ret;
} /* int cgroup_read */

void module_register(void) {
  plugin_register_config("cgroups", cgroups_config, config_keys,
                         config_keys_num);
  plugin_register_init("cgroups", cgroups_init);
  plugin_register_read("cgroups", cgroups_read);
} /* void module_register */
