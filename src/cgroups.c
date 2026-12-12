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
  metric_family_t *fam_mem_rss;
  metric_family_t *fam_mem_working_set;
  metric_family_t *fam_mem_available;
} cgroups_v2_ctx_t;

/* Bits of cgroups_v2_values_t.set, one per value. */
#define CGROUPS_V2_CPU_USER (1U << 0)
#define CGROUPS_V2_CPU_SYSTEM (1U << 1)
#define CGROUPS_V2_MEMORY_USAGE (1U << 2)
#define CGROUPS_V2_MEMORY_RSS (1U << 3)
#define CGROUPS_V2_MEMORY_WORKING_SET (1U << 4)
#define CGROUPS_V2_MEMORY_AVAILABLE (1U << 5)
/* Inputs for derived values that are not reported themselves. */
#define CGROUPS_V2_MEMORY_INACTIVE_FILE (1U << 6)
#define CGROUPS_V2_MEMORY_LIMIT (1U << 7)

/* cgroups_v2_values_t holds the values reported for a single cgroup. A value
 * is only valid if its bit is set in "set". */
typedef struct {
  unsigned int set;

  value_t cpu_user;
  value_t cpu_system;
  value_t memory_usage;
  value_t memory_rss;
  value_t memory_working_set;
  value_t memory_available;

  value_t memory_inactive_file;
  value_t memory_limit;
} cgroups_v2_values_t;

static char const *cgroups_v2_name(char const *cgroup_path) {
  char const *name = strrchr(cgroup_path, '/');
  if (name == NULL) {
    return cgroup_path;
  }

  return name + 1;
}

/* cgroups_v2_read_cpu parses "cpu.stat" in the cgroup directory "dir". */
static int cgroups_v2_read_cpu(char const *dir, cgroups_v2_values_t *values) {
  char path[PATH_MAX];
  int status = ssnprintf(path, sizeof(path), "%s/cpu.stat", dir);
  if (status < 0 || (size_t)status >= sizeof(path)) {
    ERROR("cgroups plugin: Constructing path failed: %d", status);
    return ENAMETOOLONG;
  }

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
    value_t *v = NULL;
    unsigned int bit = 0;
    if (strcmp(cpu_mode, "user") == 0) {
      v = &values->cpu_user;
      bit = CGROUPS_V2_CPU_USER;
    } else if (strcmp(cpu_mode, "system") == 0) {
      v = &values->cpu_system;
      bit = CGROUPS_V2_CPU_SYSTEM;
    } else {
      continue;
    }

    int status = parse_value(fields[1], v, METRIC_TYPE_COUNTER_FP);
    if (status != 0) {
      DEBUG("cgroups plugin: Failed to parse \"%s\": %s", fields[1],
            STRERROR(status));
      continue;
    }

    /* Convert usec to s. */
    v->counter_fp = v->counter_fp / 1e6;
    values->set |= bit;
  }

  fclose(fh);
  return 0;
}

/* cgroups_v2_read_memory parses "memory.current" in the cgroup directory
 * "dir". The file only exists if the memory controller is enabled for the
 * cgroup. */
static int cgroups_v2_read_memory(char const *dir,
                                  cgroups_v2_values_t *values) {
  char path[PATH_MAX];
  int status = ssnprintf(path, sizeof(path), "%s/memory.current", dir);
  if (status < 0 || (size_t)status >= sizeof(path)) {
    ERROR("cgroups plugin: Constructing path failed: %d", status);
    return ENAMETOOLONG;
  }

  status = parse_value_file(path, &values->memory_usage, METRIC_TYPE_UP_DOWN);
  if (status == ENOENT) {
    return 0;
  } else if (status != 0) {
    DEBUG("cgroups plugin: Failed to parse \"%s\": %s", path, STRERROR(status));
    return status;
  }

  values->set |= CGROUPS_V2_MEMORY_USAGE;
  return 0;
}

/* cgroups_v2_read_memory_stat parses "anon" and "inactive_file" from
 * "memory.stat" in the cgroup directory "dir". */
static int cgroups_v2_read_memory_stat(char const *dir,
                                       cgroups_v2_values_t *values) {
  char path[PATH_MAX];
  int status = ssnprintf(path, sizeof(path), "%s/memory.stat", dir);
  if (status < 0 || (size_t)status >= sizeof(path)) {
    ERROR("cgroups plugin: Constructing path failed: %d", status);
    return ENAMETOOLONG;
  }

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

    value_t *v = NULL;
    unsigned int bit = 0;
    if (strcmp(fields[0], "anon") == 0) {
      v = &values->memory_rss;
      bit = CGROUPS_V2_MEMORY_RSS;
    } else if (strcmp(fields[0], "inactive_file") == 0) {
      v = &values->memory_inactive_file;
      bit = CGROUPS_V2_MEMORY_INACTIVE_FILE;
    } else {
      continue;
    }

    int status = parse_value(fields[1], v, METRIC_TYPE_UP_DOWN);
    if (status != 0) {
      DEBUG("cgroups plugin: Failed to parse \"%s\": %s", fields[1],
            STRERROR(status));
      continue;
    }

    values->set |= bit;
  }

  fclose(fh);
  return 0;
}

/* cgroups_v2_read_memory_max parses "memory.max" in the cgroup directory
 * "dir". The file contains "max" if the cgroup has no memory limit, in which
 * case no limit is set. */
static int cgroups_v2_read_memory_max(char const *dir,
                                      cgroups_v2_values_t *values) {
  char path[PATH_MAX];
  int status = ssnprintf(path, sizeof(path), "%s/memory.max", dir);
  if (status < 0 || (size_t)status >= sizeof(path)) {
    ERROR("cgroups plugin: Constructing path failed: %d", status);
    return ENAMETOOLONG;
  }

  char buf[64];
  errno = 0;
  if (read_text_file_contents(path, buf, sizeof(buf)) < 0) {
    int status = errno;
    if (status == ENOENT) {
      return 0;
    }

    DEBUG("cgroups plugin: Reading \"%s\" failed: %s", path, STRERROR(status));
    return (status != 0) ? status : EIO;
  }
  strstripnewline(buf);

  if (strcmp(buf, "max") == 0) {
    return 0;
  }

  status = parse_value(buf, &values->memory_limit, METRIC_TYPE_UP_DOWN);
  if (status != 0) {
    DEBUG("cgroups plugin: Failed to parse \"%s\": %s", path, STRERROR(status));
    return status;
  }

  values->set |= CGROUPS_V2_MEMORY_LIMIT;
  return 0;
}

/* cgroups_v2_derive calculates the working set and the available memory from
 * the values read from the cgroup's files. Like cAdvisor, results are clamped
 * at zero, because the files are not read atomically. */
static void cgroups_v2_derive(cgroups_v2_values_t *values) {
  unsigned int ws_inputs =
      CGROUPS_V2_MEMORY_USAGE | CGROUPS_V2_MEMORY_INACTIVE_FILE;
  if ((values->set & ws_inputs) == ws_inputs) {
    int64_t usage = values->memory_usage.up_down;
    int64_t inactive_file = values->memory_inactive_file.up_down;

    values->memory_working_set.up_down =
        (usage > inactive_file) ? (usage - inactive_file) : 0;
    values->set |= CGROUPS_V2_MEMORY_WORKING_SET;
  }

  unsigned int avail_inputs =
      CGROUPS_V2_MEMORY_WORKING_SET | CGROUPS_V2_MEMORY_LIMIT;
  if ((values->set & avail_inputs) == avail_inputs) {
    int64_t limit = values->memory_limit.up_down;
    int64_t working_set = values->memory_working_set.up_down;

    values->memory_available.up_down =
        (limit > working_set) ? (limit - working_set) : 0;
    values->set |= CGROUPS_V2_MEMORY_AVAILABLE;
  }
}

/* cgroups_v2_append appends a metric with the cgroup's labels and an optional
 * extra label to "fam". */
static void cgroups_v2_append(metric_family_t *fam, char const *cgroup_path,
                              char const *lname, char const *lvalue,
                              value_t v) {
  metric_t m = {
      .value = v,
  };

  metric_label_set(&m, "cgroup.path", cgroup_path);
  metric_label_set(&m, "cgroup.name", cgroups_v2_name(cgroup_path));
  if (lname != NULL) {
    metric_label_set(&m, lname, lvalue);
  }

  metric_family_metric_append(fam, m);

  metric_reset(&m);
}

/* cgroups_v2_append_metrics appends all values that are set to the metric
 * families. */
static void cgroups_v2_append_metrics(cgroups_v2_ctx_t *ctx,
                                      char const *cgroup_path,
                                      cgroups_v2_values_t const *values) {
  if (values->set & CGROUPS_V2_CPU_USER) {
    cgroups_v2_append(ctx->fam_cpu, cgroup_path, "cpu.mode", "user",
                      values->cpu_user);
  }
  if (values->set & CGROUPS_V2_CPU_SYSTEM) {
    cgroups_v2_append(ctx->fam_cpu, cgroup_path, "cpu.mode", "system",
                      values->cpu_system);
  }
  if (values->set & CGROUPS_V2_MEMORY_USAGE) {
    cgroups_v2_append(ctx->fam_mem_usage, cgroup_path, NULL, NULL,
                      values->memory_usage);
  }
  if (values->set & CGROUPS_V2_MEMORY_RSS) {
    cgroups_v2_append(ctx->fam_mem_rss, cgroup_path, NULL, NULL,
                      values->memory_rss);
  }
  if (values->set & CGROUPS_V2_MEMORY_WORKING_SET) {
    cgroups_v2_append(ctx->fam_mem_working_set, cgroup_path, NULL, NULL,
                      values->memory_working_set);
  }
  if (values->set & CGROUPS_V2_MEMORY_AVAILABLE) {
    cgroups_v2_append(ctx->fam_mem_available, cgroup_path, NULL, NULL,
                      values->memory_available);
  }
}

/* cgroups_v2_callback is called for each directory, i.e. each cgroup, below
 * the cgroup v2 mount point. The root cgroup is never passed to the
 * callback. */
static int cgroups_v2_callback(const char *dirname, const char *filename,
                               void *user_data) {
  cgroups_v2_ctx_t *ctx = user_data;
  if (ctx == NULL) {
    return EINVAL;
  }

  char dir[PATH_MAX];
  int status = ssnprintf(dir, sizeof(dir), "%s/%s", dirname, filename);
  if (status < 0 || (size_t)status >= sizeof(dir)) {
    ERROR("cgroups plugin: Constructing path failed: %d", status);
    return ENAMETOOLONG;
  }

  char const *cgroup_path = string_trim_prefix(dir, ctx->path_prefix);
  if (cgroup_path == dir) {
    /* dir doesn't have the prefix. */
    return 0;
  }

  if (ignorelist_match(il_cgroup, cgroup_path)) {
    return 0;
  }

  cgroups_v2_values_t values = {0};
  int ret = 0;

  status = cgroups_v2_read_cpu(dir, &values);
  if (status != 0) {
    ret = status;
  }

  status = cgroups_v2_read_memory(dir, &values);
  if (status != 0) {
    ret = status;
  }

  status = cgroups_v2_read_memory_stat(dir, &values);
  if (status != 0) {
    ret = status;
  }

  status = cgroups_v2_read_memory_max(dir, &values);
  if (status != 0) {
    ret = status;
  }

  cgroups_v2_derive(&values);
  cgroups_v2_append_metrics(ctx, cgroup_path, &values);
  return ret;
}

static int cgroups_read_v2(cgroups_v2_ctx_t *ctx, char const *mnt) {
  unsigned int opts = WALK_DIR_RECURSIVELY | WALK_DIR_ONLY_DIRECTORIES |
                      WALK_DIR_INCLUDE_HIDDEN;

  int status = walk_directory(mnt, cgroups_v2_callback, ctx, opts);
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
      .name = "cgroup.cpu.time",
      .help =
          "Total CPU time consumed by the tasks in a cgroup, broken down by "
          "user and system time.",
      .unit = "s",
      .type = METRIC_TYPE_COUNTER_FP,
  };

  metric_family_t fam_mem_usage = {
      .name = "cgroup.memory.usage",
      .help = "Current memory usage of the cgroup, including all memory "
              "regardless of when it was accessed.",
      .unit = "By",
      .type = METRIC_TYPE_UP_DOWN,
  };

  metric_family_t fam_mem_rss = {
      .name = "cgroup.memory.rss",
      .help = "Anonymous memory used by the cgroup, such as heap and stack. "
              "Does not include page cache and shared memory.",
      .unit = "By",
      .type = METRIC_TYPE_UP_DOWN,
  };

  metric_family_t fam_mem_working_set = {
      .name = "cgroup.memory.working_set",
      .help = "Memory usage of the cgroup excluding inactive file-backed "
              "memory.",
      .unit = "By",
      .type = METRIC_TYPE_UP_DOWN,
  };

  metric_family_t fam_mem_available = {
      .name = "cgroup.memory.available",
      .help = "Memory available to the cgroup before it reaches its memory "
              "limit, i.e. the limit minus the working set.",
      .unit = "By",
      .type = METRIC_TYPE_UP_DOWN,
  };

  metric_family_t *fams[] = {
      &fam_cpu,           &fam_mem_usage, &fam_mem_rss, &fam_mem_working_set,
      &fam_mem_available,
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
      cgroups_v2_ctx_t ctx = {
          .path_prefix = mnt->dir,
          .fam_cpu = &fam_cpu,
          .fam_mem_usage = &fam_mem_usage,
          .fam_mem_rss = &fam_mem_rss,
          .fam_mem_working_set = &fam_mem_working_set,
          .fam_mem_available = &fam_mem_available,
      };

      int status = cgroups_read_v2(&ctx, mnt->dir);
      if (status != 0) {
        /* Already logged. */
        continue;
      }

      cgroup_v2_found++;
    }
  }

  cu_mount_freelist(mnt_list);

  if (!cgroup_v1_found && cgroup_v2_found == 0) {
    ERROR("cgroups plugin: Unable to read any cgroup mount point: neither a v1 "
          "mount point with the \"cpuacct\" option, nor a v2 mount point were "
          "found and read successfully.");

    for (size_t i = 0; i < STATIC_ARRAY_SIZE(fams); i++) {
      metric_family_metric_reset(fams[i]);
    }

    return ENOENT;
  }

  int ret = 0;
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(fams); i++) {
    int status = plugin_dispatch_metric_family(fams[i]);
    if (status != 0) {
      ERROR("cgroups plugin: plugin_dispatch_metric_family(\"%s\") failed: %s",
            fams[i]->name, STRERROR(status));
      ret = status;
    }

    metric_family_metric_reset(fams[i]);
  }

  return ret;
} /* int cgroup_read */

void module_register(void) {
  plugin_register_config("cgroups", cgroups_config, config_keys,
                         config_keys_num);
  plugin_register_init("cgroups", cgroups_init);
  plugin_register_read("cgroups", cgroups_read);
} /* void module_register */
