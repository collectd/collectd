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
#define plugin_dispatch_metric_family plugin_dispatch_metric_family_ethstat_test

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

/* mock plugin_dispatch_metric_family: records the submitted metrics. */
typedef struct {
  char name[64];
  char source[16];
  counter_t value;
} submission_t;

static submission_t submissions[16];
static size_t submissions_num;

int plugin_dispatch_metric_family_ethstat_test(metric_family_t const *fam) {
  if (submissions_num >= STATIC_ARRAY_SIZE(submissions)) {
    return ENOMEM;
  }

  metric_t const *m = fam->metric.ptr;
  char const *source = metric_label_get(m, "source");

  submission_t *s = submissions + submissions_num;
  sstrncpy(s->name, fam->name, sizeof(s->name));
  sstrncpy(s->source, (source != NULL) ? source : "", sizeof(s->source));
  s->value = m->value.counter;
  submissions_num++;

  return 0;
}

static submission_t const *find_submission(char const *name) {
  for (size_t i = 0; i < submissions_num; i++) {
    if (strcmp(name, submissions[i].name) == 0) {
      return submissions + i;
    }
  }
  return NULL;
}

static void reset_submissions(void) { submissions_num = 0; }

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

DEF_TEST(ethstat_add_map) {
  value_map_t *map = NULL;
  oconfig_item_t *conf;
  conf = (oconfig_item_t *)calloc(1, sizeof(oconfig_item_t));
  conf->values_num = 2;
  conf->values = (oconfig_value_t *)calloc(2, sizeof(oconfig_value_t));
  conf->values[0].value.string = strdup("rx_bytes");
  conf->values[1].value.string = strdup("RX-bytes");
  ethstat_add_map(conf);
  CHECK_NOT_NULL(value_map);
  c_avl_get(value_map, "rx_bytes", (void *)&map);
  EXPECT_EQ_STR("RX-bytes", map->type);
  EXPECT_EQ_STR("", map->type_instance);
  sfree(conf->values[0].value.string);
  sfree(conf->values[1].value.string);
  sfree(conf->values);
  sfree(conf);

  conf = (oconfig_item_t *)calloc(1, sizeof(oconfig_item_t));
  conf->values_num = 3;
  conf->values = (oconfig_value_t *)calloc(3, sizeof(oconfig_value_t));
  conf->values[0].value.string = strdup("tx_bytes");
  conf->values[1].value.string = strdup("TX-bytes");
  conf->values[2].value.string = strdup("foo");
  ethstat_add_map(conf);
  CHECK_NOT_NULL(value_map);
  c_avl_get(value_map, "tx_bytes", (void *)&map);
  EXPECT_EQ_STR("TX-bytes", map->type);
  EXPECT_EQ_STR("foo", map->type_instance);
  sfree(conf->values[0].value.string);
  sfree(conf->values[1].value.string);
  sfree(conf->values[2].value.string);
  sfree(conf->values);
  sfree(conf);
  void *key = NULL;
  void *value = NULL;
  while (c_avl_pick(value_map, &key, &value) == 0) {
    sfree(key);
    sfree(value);
  }
  c_avl_destroy(value_map);
  value_map = NULL;
  return 0;
}

DEF_TEST(read_sysfs_metrics) {
  ignorelist_t *il = ignorelist_create(/* invert = */ 0);
  ignorelist_add(il, "rx_errors");

  strset_t *names = strset_create();
  CHECK_NOT_NULL(names);
  reset_submissions();
  CHECK_ZERO(read_sysfs_metrics("eth0", il, names));

  /* rx_errors is excluded. */
  EXPECT_EQ_INT(1, submissions_num);
  submission_t const *s = find_submission("rx_bytes");
  CHECK_NOT_NULL(s);
  EXPECT_EQ_STR(SOURCE_SYSFS, s->source);
  EXPECT_EQ_UINT64(999, s->value);
  OK(find_submission("rx_errors") == NULL);

  EXPECT_EQ_UINT64(1, strset_size(names));
  EXPECT_EQ_INT(true, strset_contains(names, "rx_bytes"));

  /* An interface that does not exist is an error. */
  strset_reset(names);
  OK(read_sysfs_metrics("eth1", il, names) != 0);
  EXPECT_EQ_UINT64(0, strset_size(names));

  /* The interface name must not be used to escape the sysfs directory. */
  EXPECT_EQ_INT(EINVAL, read_sysfs_metrics("../net/eth0", il, names));

  strset_destroy(names);
  ignorelist_free(il);
  return 0;
}

DEF_TEST(read_ethtool_metrics) {
  ignorelist_t *il = ignorelist_create(/* invert = */ 0);

  /* Counters in "exclude" are skipped. */
  strset_t *exclude = strset_create();
  CHECK_NOT_NULL(exclude);
  CHECK_ZERO(strset_add(exclude, "rx_bytes"));
  reset_submissions();
  CHECK_ZERO(read_ethtool_metrics("eth0", il, exclude));
  strset_destroy(exclude);
  EXPECT_EQ_INT(1, submissions_num);
  submission_t const *s = find_submission("tx_bytes");
  CHECK_NOT_NULL(s);
  EXPECT_EQ_STR(SOURCE_ETH, s->source);
  EXPECT_EQ_UINT64(5678, s->value);

  /* Counters on the ignorelist are skipped. */
  ignorelist_add(il, "tx_bytes");
  reset_submissions();
  CHECK_ZERO(read_ethtool_metrics("eth0", il, NULL));
  EXPECT_EQ_INT(1, submissions_num);
  s = find_submission("rx_bytes");
  CHECK_NOT_NULL(s);
  EXPECT_EQ_STR(SOURCE_ETH, s->source);
  EXPECT_EQ_UINT64(1234, s->value);

  ignorelist_free(il);
  return 0;
}

DEF_TEST(ethstat_read_interface) {
  interface_metrics_t group = {
      .ignorelist_ethtool = ignorelist_create(/* invert = */ 0),
      .ignorelist_sysfs = ignorelist_create(/* invert = */ 0),
      .use_sys_class_net = true,
  };

  /* rx_bytes is available from both sources and only submitted from sysfs. */
  reset_submissions();
  ethstat_read_interface(&group, "eth0");
  EXPECT_EQ_INT(3, submissions_num);

  submission_t const *s = find_submission("rx_bytes");
  CHECK_NOT_NULL(s);
  EXPECT_EQ_STR(SOURCE_SYSFS, s->source);
  EXPECT_EQ_UINT64(999, s->value);

  s = find_submission("rx_errors");
  CHECK_NOT_NULL(s);
  EXPECT_EQ_STR(SOURCE_SYSFS, s->source);

  s = find_submission("tx_bytes");
  CHECK_NOT_NULL(s);
  EXPECT_EQ_STR(SOURCE_ETH, s->source);

  /* A counter excluded from sysfs is submitted from ethtool instead. */
  ignorelist_add(group.ignorelist_sysfs, "rx_bytes");
  reset_submissions();
  ethstat_read_interface(&group, "eth0");
  EXPECT_EQ_INT(3, submissions_num);
  s = find_submission("rx_bytes");
  CHECK_NOT_NULL(s);
  EXPECT_EQ_STR(SOURCE_ETH, s->source);
  EXPECT_EQ_UINT64(1234, s->value);

  /* Without UseSysClassNet, all counters come from ethtool. */
  group.use_sys_class_net = false;
  reset_submissions();
  ethstat_read_interface(&group, "eth0");
  EXPECT_EQ_INT(2, submissions_num);
  OK(find_submission("rx_errors") == NULL);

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
  RUN_TEST(ethstat_add_map);
  RUN_TEST(read_sysfs_metrics);
  RUN_TEST(read_ethtool_metrics);
  RUN_TEST(ethstat_read_interface);

  teardown_sysfs();
  END_TEST;
}
