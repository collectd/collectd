/**
 * collectd - src/cpufreq.c
 * Copyright (C) 2005-2007  Peter Holik
 * Copyright (C) 2024       Florian Forster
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
 *   Peter Holik <peter at holik.at>
 *   Florian Forster <octo at collectd.org>
 **/

#include "daemon/collectd.h"
#include "daemon/plugin.h"
#include "utils/common/common.h"

static char const *const cpu_logical_number = "cpu.logical_number";

#if KERNEL_FREEBSD
#include <sys/sysctl.h>
#include <sys/types.h>
#endif

#if KERNEL_LINUX
static bool cpu_is_online(char const *cpu_dir) {
  // Check whether the CPU is online.
  char path[PATH_MAX];
  ssnprintf(path, sizeof(path), "%s/devices/system/cpu/%s/online", sys_dir(),
            cpu_dir);

  value_t v = {0};
  int status = parse_value_file(path, &v, DS_TYPE_GAUGE);
  if (status == ENOENT) {
    // The CPU is not hot-pluggable, so we can assume it's online.
    return true;
  }
  if (status != 0) {
    WARNING("cpufreq plugin: parse_value_file(\"%s\") failed: %s", path,
            STRERROR(status));
    return false;
  }

  return v.gauge != 0;
}

static int cpufreq_walk_callback(char const *dir, char const *entry,
                                 void *user_data) {
  // Skip all entries that cannot match "cpu<num>".
  if (strlen(entry) < 4 || strncmp("cpu", entry, strlen("cpu")) != 0) {
    return 0;
  }

  metric_family_t *fam = user_data;
  char const *logical_number = entry + strlen("cpu");

  // Verify that the logical number is a valid integer.
  for (size_t i = 0; logical_number[i] != 0; i++) {
    if (!isdigit((int)logical_number[i])) {
      return 0;
    }
  }

  if (!cpu_is_online(entry)) {
    return 0;
  }

  char scaling_cur_freq[PATH_MAX];
  ssnprintf(scaling_cur_freq, sizeof(scaling_cur_freq),
            "%s/%s/cpufreq/scaling_cur_freq", dir, entry);

  value_t v = {0};
  int status = parse_value_file(scaling_cur_freq, &v, DS_TYPE_GAUGE);
  if (status == ENOENT) {
    // The CPU does not support frequency scaling, skip it.
    return 0;
  }
  if (status != 0) {
    WARNING("cpufreq plugin: parse_value_file(\"%s\") failed: %s",
            scaling_cur_freq, STRERROR(status));
    return 0;
  }

  /* convert kHz to Hz */
  v.gauge *= 1000.0;

  metric_family_append(fam, cpu_logical_number, logical_number, v, NULL);

  return 0;
}

static int cpufreq_read_linux(metric_family_t *fam) {
  char system_cpu[PATH_MAX];
  snprintf(system_cpu, sizeof(system_cpu), "%s/devices/system/cpu", sys_dir());

  return walk_directory(system_cpu, cpufreq_walk_callback, fam,
                        WALK_DIR_ONLY_DIRECTORIES);
}

#elif KERNEL_FREEBSD
static int cpufreq_read_freebsd(metric_family_t *fam) {
  long nproc = sysconf(_SC_NPROCESSORS_ONLN);
  if (nproc == -1) {
    ERROR("cpufreq plugin: sysconf(_SC_NPROCESSORS_ONLN) failed: %s", STRERRNO);
    return errno;
  }

  for (long i = 0; i < nproc; i++) {
    char mib[64] = {0};
    snprintf(mib, sizeof(mib), "dev.cpu.%ld.freq", i);

    int mhz = 0;
    size_t mhz_len = sizeof(mhz);
    int err = sysctlbyname(mib, &mhz, &mhz_len, NULL, 0);
    if (err) {
      WARNING("cpufreq plugin: sysctl \"%s\" failed: %s", mib, STRERRNO);
      continue;
    }

    value_t v = {.gauge = (gauge_t)mhz * 1e6};

    char label_value[32] = {0};
    snprintf(label_value, sizeof(label_value), "%ld", i);
    metric_family_append(fam, cpu_logical_number, label_value, v, NULL);
  }
  return 0;
}
#endif

static int cpufreq_read(void) {
  metric_family_t fam = {
      .name = "system.cpu.frequency",
      .help = "Operating frequency of the logical CPU in Hertz.",
      .unit = "Hz",
      .type = METRIC_TYPE_GAUGE,
  };

#if KERNEL_LINUX
  int err = cpufreq_read_linux(&fam);
#elif KERNEL_FREEBSD
  int err = cpufreq_read_freebsd(&fam);
#endif
  if (!err) {
    err = plugin_dispatch_metric_family(&fam);
  }
  metric_family_metric_reset(&fam);
  return err;
} /* int cpufreq_read */

void module_register(void) { plugin_register_read("cpufreq", cpufreq_read); }
