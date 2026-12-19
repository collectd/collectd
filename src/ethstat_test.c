/**
 * collectd - src/ethstat_test.c
 * MIT License
 *
 * Copyright (C) 2021  Intel Corporation. All rights reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 *
 * Authors:
 *   Bartlomiej Kotlowski <bartlomiej.kotlowski@intel.com>
 **/
#include "ethstat.c"
#include "testing.h"

/* mock ioctl(2): the driver reports two counters. */
#define MOCK_ETHTOOL_STATS_NUM 2
static char const *mock_ethtool_names[MOCK_ETHTOOL_STATS_NUM] = {"rx_bytes",
                                                                 "tx_bytes"};
static uint64_t mock_ethtool_values[MOCK_ETHTOOL_STATS_NUM] = {1234, 5678};

int ioctl(int __fd, unsigned long int __request, ...) {
  va_list valist;
  va_start(valist, __request);
  struct ifreq *ifr = va_arg(valist, struct ifreq *);
  va_end(valist);

  uint32_t ethcmd = 0;
  memcpy(&ethcmd, ifr->ifr_data, sizeof(ethcmd));

  switch (ethcmd) {
  case ETHTOOL_GDRVINFO: {
    struct ethtool_drvinfo *drvinfo = (void *)ifr->ifr_data;
    drvinfo->n_stats = MOCK_ETHTOOL_STATS_NUM;
    return 0;
  }
  case ETHTOOL_GSTRINGS: {
    struct ethtool_gstrings *strings = (void *)ifr->ifr_data;
    for (size_t i = 0; i < MOCK_ETHTOOL_STATS_NUM; i++) {
      strncpy((char *)&strings->data[i * ETH_GSTRING_LEN],
              mock_ethtool_names[i], ETH_GSTRING_LEN);
    }
    return 0;
  }
  case ETHTOOL_GSTATS: {
    struct ethtool_stats *stats = (void *)ifr->ifr_data;
    memcpy(stats->data, mock_ethtool_values, sizeof(mock_ethtool_values));
    return 0;
  }
  }

  errno = EOPNOTSUPP;
  return -1;
}

/* find_metric returns the metric in fam with the label "lname" set to
 * "lvalue", or NULL. If lname is NULL, the first metric is returned. */
static metric_t *find_metric(metric_family_t *fam, char const *lname,
                             char const *lvalue) {
  for (size_t i = 0; i < fam->metric.num; i++) {
    metric_t *m = fam->metric.ptr + i;
    if (lname == NULL) {
      return m;
    }
    char const *v = metric_label_get(m, lname);
    if (v != NULL && strcmp(v, lvalue) == 0) {
      return m;
    }
  }
  return NULL;
}

static size_t count_metrics(metric_family_t const *fams) {
  size_t total = 0;
  for (size_t i = 0; i < FAM_MAX; i++) {
    total += fams[i].metric.num;
  }
  return total;
}

static void reset_fams(metric_family_t *fams) {
  for (size_t i = 0; i < FAM_MAX; i++) {
    metric_family_metric_reset(&fams[i]);
  }
}

/* fake sysfs: <sysfs_root>/class/net/eth0/statistics/{rx_bytes,rx_errors} */
static char sysfs_root[] = "/tmp/ethstat_test.XXXXXX";

static char const *sysfs_dirs[] = {
    "class",
    "class/net",
    "class/net/eth0",
    "class/net/eth0/statistics",
};

static struct {
  char const *name;
  char const *content;
} sysfs_files[] = {
    {"class/net/eth0/statistics/rx_bytes", "999\n"},
    {"class/net/eth0/statistics/rx_errors", "7\n"},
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

  for (size_t i = STATIC_ARRAY_SIZE(sysfs_dirs); i > 0; i--) {
    char path[PATH_MAX];
    ssnprintf(path, sizeof(path), "%s/%s", sysfs_root, sysfs_dirs[i - 1]);
    rmdir(path);
  }

  rmdir(sysfs_root);
}
/* END mock */

DEF_TEST(check_name) {
  bool b_ret;
  b_ret = check_name("rx_bytes", 8); // size ok
  OK1(b_ret == VALID_NAME, "expect true (VALID_NAME)");

  b_ret = check_name("rx_bytes", 9); // size too big
  OK1(b_ret == VALID_NAME, "expect true (VALID_NAME)");

  b_ret = check_name("rx_bytes", 7); // size too small
  OK1(b_ret == INVALID_NAME, "expect false (INVALID_NAME)");

  b_ret = check_name("../foo/rx_bytes", 15);
  OK1(b_ret == INVALID_NAME, "expect false (INVALID_NAME)");

  b_ret = check_name(NULL, 11);
  OK1(b_ret == INVALID_NAME, "expect false (INVALID_NAME)");
  return 0;
}

DEF_TEST(create_new_interfaces_group) {
  char eth0[] = "eth0", eth1[] = "eth1";
  oconfig_value_t values[] = {
      {.value.string = eth0, .type = OCONFIG_TYPE_STRING},
      {.value.string = eth1, .type = OCONFIG_TYPE_STRING},
  };
  oconfig_item_t conf = {
      .values = values,
      .values_num = STATIC_ARRAY_SIZE(values),
  };

  interface_metrics_t group = {0};
  CHECK_ZERO(create_new_interfaces_group(&conf, &group));

  EXPECT_EQ_INT(2, group.interfaces_num);
  EXPECT_EQ_STR("eth0", group.interfaces[0]);
  EXPECT_EQ_STR("eth1", group.interfaces[1]);
  OK(group.use_sys_class_net == false);
  CHECK_NOT_NULL(group.ignorelist_ethtool);
  CHECK_NOT_NULL(group.ignorelist_sysfs);
  EXPECT_EQ_INT(1, interfaces_group_num);
  EXPECT_EQ_INT(0, ignorelist_match(group.ignorelist_ethtool, "rx_bytes"));

  free_interfaces_group(&group);
  interfaces_group_num = 0;
  return 0;
}

DEF_TEST(ethstat_submit_value) {
  /* metrics[] is searched with bsearch(3) and must be sorted by name. */
  for (size_t i = 1; i < STATIC_ARRAY_SIZE(metrics); i++) {
    OK(strcmp(metrics[i - 1].name, metrics[i].name) < 0);
  }

  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  /* system.network.* metric: uses network.interface.name, no hw.* labels. */
  CHECK_ZERO(ethstat_submit_value("eth0", "rx_bytes", 123, SOURCE_ETH, fams));
  EXPECT_EQ_INT(1, count_metrics(fams));
  metric_t *m = find_metric(&fams[FAM_IO], "network.io.direction", "receive");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_UINT64(123, m->value.counter);
  EXPECT_EQ_STR("eth0", metric_label_get(m, "network.interface.name"));
  EXPECT_EQ_STR("ethstat", metric_label_get(m, "collectd.plugin"));
  EXPECT_EQ_STR(SOURCE_ETH, metric_label_get(m, "collectd.source"));
  OK(metric_label_get(m, "hw.id") == NULL);
  OK(metric_label_get(m, "hw.type") == NULL);
  reset_fams(fams);

  /* hw.network.* metric: uses hw.id, no hw.type. */
  CHECK_ZERO(
      ethstat_submit_value("eth0", "tx_broadcast", 45, SOURCE_ETH, fams));
  EXPECT_EQ_INT(1, count_metrics(fams));
  m = find_metric(&fams[FAM_BROADCAST_PACKETS], "network.io.direction",
                  "transmit");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_UINT64(45, m->value.counter);
  EXPECT_EQ_STR("eth0", metric_label_get(m, "hw.id"));
  OK(metric_label_get(m, "hw.type") == NULL);
  OK(metric_label_get(m, "network.interface.name") == NULL);
  reset_fams(fams);

  /* hw.errors metric: uses hw.id, hw.type=network, and error.type. */
  CHECK_ZERO(
      ethstat_submit_value("eth0", "rx_crc_errors", 6, SOURCE_SYSFS, fams));
  EXPECT_EQ_INT(1, count_metrics(fams));
  m = find_metric(&fams[FAM_HW_ERRORS], "error.type", "crc");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_UINT64(6, m->value.counter);
  EXPECT_EQ_STR("eth0", metric_label_get(m, "hw.id"));
  EXPECT_EQ_STR("network", metric_label_get(m, "hw.type"));
  EXPECT_EQ_STR("receive", metric_label_get(m, "network.io.direction"));
  EXPECT_EQ_STR(SOURCE_SYSFS, metric_label_get(m, "collectd.source"));
  reset_fams(fams);

  /* Disabled metrics are silently ignored. */
  CHECK_ZERO(ethstat_submit_value("eth0", "collisions", 1, SOURCE_SYSFS, fams));
  CHECK_ZERO(
      ethstat_submit_value("eth0", "rx_length_errors", 2, SOURCE_SYSFS, fams));
  EXPECT_EQ_INT(0, count_metrics(fams));

  /* Unprefixed "multicast" is a legacy duplicate of "rx_multicast". */
  CHECK_ZERO(ethstat_submit_value("eth0", "multicast", 10, SOURCE_SYSFS, fams));
  EXPECT_EQ_INT(0, count_metrics(fams));
  CHECK_ZERO(
      ethstat_submit_value("eth0", "rx_multicast", 10, SOURCE_SYSFS, fams));
  EXPECT_EQ_INT(1, count_metrics(fams));
  reset_fams(fams);

  /* Unknown metrics return ENOENT. */
  EXPECT_EQ_INT(ENOENT, ethstat_submit_value("eth0", "unknown_counter", 1,
                                             SOURCE_ETH, fams));
  EXPECT_EQ_INT(0, count_metrics(fams));

  return 0;
}

DEF_TEST(read_sysfs_metrics) {
  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  ignorelist_t *il = ignorelist_create(/* invert = */ 0);
  ignorelist_add(il, "rx_errors");

  strset_t *names = strset_create();
  CHECK_NOT_NULL(names);
  CHECK_ZERO(read_sysfs_metrics("eth0", il, names, fams));

  /* rx_errors is excluded. */
  EXPECT_EQ_INT(1, count_metrics(fams));
  metric_t *m = find_metric(&fams[FAM_IO], "network.io.direction", "receive");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_STR(SOURCE_SYSFS, metric_label_get(m, "collectd.source"));
  EXPECT_EQ_STR("eth0", metric_label_get(m, "network.interface.name"));
  EXPECT_EQ_UINT64(999, m->value.counter);
  EXPECT_EQ_INT(0, fams[FAM_NETWORK_ERRORS].metric.num);

  EXPECT_EQ_UINT64(1, strset_size(names));
  EXPECT_EQ_INT(true, strset_contains(names, "rx_bytes"));

  reset_fams(fams);

  /* An interface that does not exist is an error. */
  strset_reset(names);
  OK(read_sysfs_metrics("eth1", il, names, fams) != 0);
  EXPECT_EQ_UINT64(0, strset_size(names));
  EXPECT_EQ_INT(0, count_metrics(fams));

  /* The interface name must not be used to escape the sysfs directory. */
  EXPECT_EQ_INT(EINVAL, read_sysfs_metrics("../net/eth0", il, names, fams));
  EXPECT_EQ_INT(0, count_metrics(fams));

  reset_fams(fams);
  strset_destroy(names);
  ignorelist_free(il);
  return 0;
}

DEF_TEST(read_ethtool_metrics) {
  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  ignorelist_t *il = ignorelist_create(/* invert = */ 0);

  /* Counters in "exclude" are skipped. */
  strset_t *exclude = strset_create();
  CHECK_NOT_NULL(exclude);
  CHECK_ZERO(strset_add(exclude, "rx_bytes"));
  CHECK_ZERO(read_ethtool_metrics("eth0", il, exclude, fams));
  strset_destroy(exclude);
  EXPECT_EQ_INT(1, count_metrics(fams));
  metric_t *m = find_metric(&fams[FAM_IO], "network.io.direction", "transmit");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_STR(SOURCE_ETH, metric_label_get(m, "collectd.source"));
  EXPECT_EQ_UINT64(5678, m->value.counter);
  OK(find_metric(&fams[FAM_IO], "network.io.direction", "receive") == NULL);

  reset_fams(fams);

  /* Counters on the ignorelist are skipped. */
  ignorelist_add(il, "tx_bytes");
  CHECK_ZERO(read_ethtool_metrics("eth0", il, NULL, fams));
  EXPECT_EQ_INT(1, count_metrics(fams));
  m = find_metric(&fams[FAM_IO], "network.io.direction", "receive");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_STR(SOURCE_ETH, metric_label_get(m, "collectd.source"));
  EXPECT_EQ_UINT64(1234, m->value.counter);
  OK(find_metric(&fams[FAM_IO], "network.io.direction", "transmit") == NULL);

  reset_fams(fams);
  ignorelist_free(il);
  return 0;
}

DEF_TEST(ethstat_read_interface) {
  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  interface_metrics_t group = {
      .ignorelist_ethtool = ignorelist_create(/* invert = */ 0),
      .ignorelist_sysfs = ignorelist_create(/* invert = */ 0),
      .use_sys_class_net = true,
  };

  /* rx_bytes is available from both sources and only submitted from sysfs. */
  ethstat_read_interface(&group, "eth0", fams);
  EXPECT_EQ_INT(3, count_metrics(fams));

  metric_t *m = find_metric(&fams[FAM_IO], "network.io.direction", "receive");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_STR(SOURCE_SYSFS, metric_label_get(m, "collectd.source"));
  EXPECT_EQ_UINT64(999, m->value.counter);

  m = find_metric(&fams[FAM_NETWORK_ERRORS], "network.io.direction", "receive");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_STR(SOURCE_SYSFS, metric_label_get(m, "collectd.source"));
  EXPECT_EQ_UINT64(7, m->value.counter);

  m = find_metric(&fams[FAM_IO], "network.io.direction", "transmit");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_STR(SOURCE_ETH, metric_label_get(m, "collectd.source"));
  EXPECT_EQ_UINT64(5678, m->value.counter);

  reset_fams(fams);

  /* A counter excluded from sysfs is submitted from ethtool instead. */
  ignorelist_add(group.ignorelist_sysfs, "rx_bytes");
  ethstat_read_interface(&group, "eth0", fams);
  EXPECT_EQ_INT(3, count_metrics(fams));
  m = find_metric(&fams[FAM_IO], "network.io.direction", "receive");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_STR(SOURCE_ETH, metric_label_get(m, "collectd.source"));
  EXPECT_EQ_UINT64(1234, m->value.counter);

  reset_fams(fams);

  /* Without UseSysClassNet, all counters come from ethtool. */
  group.use_sys_class_net = false;
  ethstat_read_interface(&group, "eth0", fams);
  EXPECT_EQ_INT(2, count_metrics(fams));
  EXPECT_EQ_INT(0, fams[FAM_NETWORK_ERRORS].metric.num);

  reset_fams(fams);
  free_interfaces_group(&group);
  return 0;
}

int main(void) {
  if (setup_sysfs() != 0) {
    fprintf(stderr, "Setting up the fake sysfs in %s failed.\n", sysfs_root);
    teardown_sysfs();
    return 1;
  }

  RUN_TEST(check_name);
  RUN_TEST(create_new_interfaces_group);
  RUN_TEST(ethstat_submit_value);
  RUN_TEST(read_sysfs_metrics);
  RUN_TEST(read_ethtool_metrics);
  RUN_TEST(ethstat_read_interface);

  teardown_sysfs();
  END_TEST;
}
