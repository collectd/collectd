/**
 * collectd - src/cpufreq_test.c
 * Copyright (C) 2026      Florian octo Forster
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
 *   Florian octo Forster <octo at collectd.org>
 **/

#include "cpufreq.c" /* sic */
#include "plugin_mock.h"
#include "testing.h"

#if !KERNEL_LINUX
#error "This test requires the Linux back end."
#endif

/* fake sysfs:
 *   <sysfs_root>/devices/system/cpu/<cpu>[/online][/cpufreq/scaling_cur_freq]
 */
static char sysfs_root[] = "/tmp/cpufreq_test.XXXXXX";

static char const *sysfs_dirs[] = {
    "devices",
    "devices/system",
    "devices/system/cpu",
    "devices/system/cpu/cpu0",
    "devices/system/cpu/cpu0/cpufreq",
    "devices/system/cpu/cpu1",
    "devices/system/cpu/cpu1/cpufreq",
    "devices/system/cpu/cpu2",
    "devices/system/cpu/cpu2/cpufreq",
    "devices/system/cpu/cpu3",
    "devices/system/cpu/cpu4",
    "devices/system/cpu/cpu4/cpufreq",
    "devices/system/cpu/cpuidle",
};

static struct {
  char const *name;
  char const *content;
} sysfs_files[] = {
    {"devices/system/cpu/cpu0/online", "1\n"},
    {"devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", "1700000\n"},
    {"devices/system/cpu/cpu1/online", "0\n"},
    {"devices/system/cpu/cpu1/cpufreq/scaling_cur_freq", "2200000\n"},
    {"devices/system/cpu/cpu2/cpufreq/scaling_cur_freq", "2600000\n"},
    {"devices/system/cpu/cpu3/online", "1\n"},
    {"devices/system/cpu/cpu4/online", "1\n"},
    {"devices/system/cpu/cpu4/cpufreq/scaling_cur_freq", "foobar\n"},
    /* Not a directory, so walk_directory skips it. */
    {"devices/system/cpu/modalias", "x\n"},
};

static int setup_sysfs(void) {
  if (mkdtemp(sysfs_root) == NULL) {
    return errno;
  }

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(sysfs_dirs); i++) {
    char path[PATH_MAX];
    ssnprintf(path, sizeof(path), "%s/%s", sysfs_root, sysfs_dirs[i]);
    if (mkdir(path, 0700) != 0) {
      return errno;
    }
  }

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(sysfs_files); i++) {
    char path[PATH_MAX];
    ssnprintf(path, sizeof(path), "%s/%s", sysfs_root, sysfs_files[i].name);
    FILE *fh = fopen(path, "w");
    if (fh == NULL) {
      return errno;
    }
    fputs(sysfs_files[i].content, fh);
    fclose(fh);
  }

  return global_option_set("SysDir", sysfs_root, /* from_cli = */ false);
}

static void teardown_sysfs(void) {
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(sysfs_files); i++) {
    char path[PATH_MAX];
    ssnprintf(path, sizeof(path), "%s/%s", sysfs_root, sysfs_files[i].name);
    unlink(path);
  }

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(sysfs_dirs); i++) {
    char path[PATH_MAX];
    ssnprintf(path, sizeof(path), "%s/%s", sysfs_root,
              sysfs_dirs[STATIC_ARRAY_SIZE(sysfs_dirs) - i - 1]);
    rmdir(path);
  }

  rmdir(sysfs_root);
}

/* find_metric returns the metric in fam with the label "lname" set to
 * "lvalue", or NULL. */
static metric_t *find_metric(metric_family_t const *fam, char const *lname,
                             char const *lvalue) {
  for (size_t i = 0; i < fam->metric.num; i++) {
    metric_t *m = fam->metric.ptr + i;
    char const *value = metric_label_get(m, lname);
    if ((value != NULL) && (strcmp(value, lvalue) == 0)) {
      return m;
    }
  }
  return NULL;
}

static metric_family_t *dispatched_fam;

static int capture_dispatch(metric_family_t const *fam) {
  dispatched_fam = metric_family_clone(fam);
  if (dispatched_fam == NULL) {
    return errno;
  }
  return 0;
}

DEF_TEST(cpufreq_read) {
  struct {
    char const *entry; /* sysfs entry, also used as the case name. */
    char const *label; /* expected value of the cpu.logical_number label. */
    bool want;
    uint64_t want_value; /* Hz */
  } cases[] = {
      {
          .entry = "cpu0",
          .label = "0",
          .want = true,
          .want_value = 1700000000, /* 1700000 kHz */
      },
      {
          .entry = "cpu1", /* offline CPU */
          .label = "1",
          .want = false,
      },
      {
          .entry = "cpu2", /* not hot-pluggable: no online file */
          .label = "2",
          .want = true,
          .want_value = 2600000000, /* 2600000 kHz */
      },
      {
          .entry = "cpu3", /* no frequency scaling */
          .label = "3",
          .want = false,
      },
      {
          .entry = "cpu4", /* unparsable value */
          .label = "4",
          .want = false,
      },
      {
          .entry = "cpuidle", /* not a logical CPU */
          .label = "idle",
          .want = false,
      },
      {
          .entry = "modalias", /* not a directory */
          .label = "alias",
          .want = false,
      },
  };

  CHECK_ZERO(setup_sysfs());
  CHECK_ZERO(fake_plugin_dispatch_metric_family(capture_dispatch));

  CHECK_ZERO(cpufreq_read());

  /* The family definition is the plugin's public interface. */
  CHECK_NOT_NULL(dispatched_fam);
  EXPECT_EQ_STR("system.cpu.frequency", dispatched_fam->name);
  EXPECT_EQ_STR("Hz", dispatched_fam->unit);
  EXPECT_EQ_INT(METRIC_TYPE_GAUGE, dispatched_fam->type);

  size_t want_num = 0;
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].entry);

    metric_t *m =
        find_metric(dispatched_fam, cpu_logical_number, cases[i].label);
    if (!cases[i].want) {
      EXPECT_EQ_PTR(NULL, m);
      continue;
    }

    CHECK_NOT_NULL(m);
    EXPECT_EQ_UINT64(cases[i].want_value, (uint64_t)m->value.gauge);
    want_num++;
  }

  EXPECT_EQ_UINT64(want_num, dispatched_fam->metric.num);

  metric_family_free(dispatched_fam);
  teardown_sysfs();
  return 0;
}

int main(void) {
  RUN_TEST(cpufreq_read);

  END_TEST;
}
