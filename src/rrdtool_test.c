/**
 * collectd - src/rrdtool_test.c
 * Copyright (C) 2026  Florian octo Forster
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
 **/

#include "rrdtool.c"
#include "testing.h"

#include <stdbool.h>

#define MAX_LABELS 4

typedef struct {
  char const *name;
  char const *value;
} test_label_t;

DEF_TEST(metric_to_filename) {
  struct {
    char const *name;
    char const *datadir;
    char const *family_name;
    test_label_t resource[MAX_LABELS];
    test_label_t labels[MAX_LABELS];
    char const *want;
    bool want_err;
  } cases[] = {
      {
          .name = "resource and metric labels",
          .datadir = "/var/lib/collectd/rrd",
          .family_name = "system.load",
          .resource = {{"host.name", "router78"}},
          .labels = {{"duration", "1m"}},
          .want = "/var/lib/collectd/rrd/router78/system.load/1m.rrd",
      },
      {
          .name = "no datadir",
          .family_name = "system.load",
          .resource = {{"host.name", "router78"}},
          .labels = {{"duration", "1m"}},
          .want = "router78/system.load/1m.rrd",
      },
      {
          .name = "no metric labels",
          .datadir = "/rrd",
          .family_name = "system.context_switches",
          .resource = {{"host.name", "router78"}},
          .want = "/rrd/router78/system.context_switches/value.rrd",
      },
      {
          .name = "no resource labels is an error",
          .datadir = "/rrd",
          .family_name = "system.load",
          .labels = {{"duration", "1m"}},
          .want_err = true,
      },
      {
          .name = "unknown service is skipped",
          .datadir = "/rrd",
          .family_name = "system.load",
          .resource = {{"host.name", "router78"},
                       {"service.name", "unknown_service:collectd"}},
          .labels = {{"duration", "1m"}},
          .want = "/rrd/router78/system.load/1m.rrd",
      },
      {
          .name = "unknown service only is an error",
          .datadir = "/rrd",
          .family_name = "system.load",
          .resource = {{"service.name", "unknown_service:collectd"}},
          .labels = {{"duration", "1m"}},
          .want_err = true,
      },
      {
          .name = "known service is kept",
          .datadir = "/rrd",
          .family_name = "system.load",
          .resource = {{"host.name", "router78"}, {"service.name", "collectd"}},
          .labels = {{"duration", "1m"}},
          .want = "/rrd/router78-collectd/system.load/1m.rrd",
      },
      {
          .name = "service name that is not the default is kept",
          .datadir = "/rrd",
          .family_name = "system.load",
          .resource = {{"host.name", "router78"},
                       {"other", "unknown_service:x"}},
          .labels = {{"duration", "1m"}},
          .want = "/rrd/router78-unknown_service:x/system.load/1m.rrd",
      },
      {
          .name = "multiple metric labels are joined by a dash",
          .datadir = "/rrd",
          .family_name = "system.network.io",
          .resource = {{"host.name", "router78"}},
          .labels = {{"system.device", "eth0"},
                     {"network.io.direction", "receive"}},
          .want = "/rrd/router78/system.network.io/receive-eth0.rrd",
      },
      {
          .name = "special characters in label values",
          .datadir = "/rrd",
          .family_name = "system.network.io",
          .resource = {{"host.name", "router78"}},
          .labels = {{"a", "x/y"}, {"b", "::1"}, {"c", "p-q"}},
          .want = "/rrd/router78/system.network.io/x_y-::1-p_q.rrd",
      },
      {
          .name = "special characters keep label sets distinct",
          .datadir = "/rrd",
          .family_name = "f",
          .resource = {{"host.name", "h"}},
          .labels = {{"a", "x"}, {"b", "y-z"}},
          .want = "/rrd/h/f/x-y_z.rrd",
      },
      {
          .name = "special characters in family name",
          .datadir = "/rrd",
          .family_name = "a/b:c",
          .resource = {{"host.name", "h"}},
          .labels = {{"a", "x"}},
          .want = "/rrd/h/a_b:c/x.rrd",
      },
      {
          .name = "leading period in first label value",
          .datadir = "/rrd",
          .family_name = "f",
          .resource = {{"host.name", ".."}},
          .labels = {{"a", ".."}},
          .want = "/rrd/_./f/_..rrd",
      },
      {
          .name = "leading period in later label value",
          .datadir = "/rrd",
          .family_name = "f",
          .resource = {{"host.name", "h"}},
          .labels = {{"a", "x"}, {"b", ".y"}},
          .want = "/rrd/h/f/x-.y.rrd",
      },
      {
          .name = "leading period in family name",
          .datadir = "/rrd",
          .family_name = "..",
          .resource = {{"host.name", "h"}},
          .labels = {{"a", "x"}},
          .want = "/rrd/h/_./x.rrd",
      },
      {
          .name = "period in the middle of a value",
          .datadir = "/rrd",
          .family_name = "ping",
          .resource = {{"host.name", "router78"}},
          .labels = {{"server.address", "87.92.0.1"}},
          .want = "/rrd/router78/ping/87.92.0.1.rrd",
      },
  };

  for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
    printf("# Case %zu: %s\n", i, cases[i].name);

    char *datadir_copy = cases[i].datadir ? strdup(cases[i].datadir) : NULL;
    datadir = datadir_copy;

    metric_family_t fam = {
        .name = strdup(cases[i].family_name),
        .type = METRIC_TYPE_GAUGE,
    };
    for (size_t j = 0; j < MAX_LABELS && cases[i].resource[j].name; j++) {
      CHECK_ZERO(label_set_add(&fam.resource, cases[i].resource[j].name,
                               cases[i].resource[j].value));
    }

    metric_t m = {.family = &fam};
    for (size_t j = 0; j < MAX_LABELS && cases[i].labels[j].name; j++) {
      /* metric_label_set() removes labels with an empty value, so add the
       * label to the set directly. */
      CHECK_ZERO(label_set_add(&m.label, cases[i].labels[j].name,
                               cases[i].labels[j].value));
    }

    char path[PATH_MAX] = {0};
    strbuf_t buf = STRBUF_CREATE_FIXED(path, sizeof(path));
    if (cases[i].want_err) {
      OK(metric_to_filename(&buf, &m) != 0);
    } else {
      CHECK_ZERO(metric_to_filename(&buf, &m));
      EXPECT_EQ_STR(cases[i].want, path);
    }

    label_set_reset(&m.label);
    label_set_reset(&fam.resource);
    free(fam.name);
    datadir = NULL;
    free(datadir_copy);
  }

  return 0;
}

DEF_TEST(metric_to_filename_truncated) {
  char const *want = "router78/system.load/1m.rrd";

  metric_family_t fam = {.name = "system.load", .type = METRIC_TYPE_GAUGE};
  CHECK_ZERO(label_set_add(&fam.resource, "host.name", "router78"));
  metric_t m = {.family = &fam};
  CHECK_ZERO(label_set_add(&m.label, "duration", "1m"));
  datadir = NULL;

  char path[64];

  /* One byte less than required, including the terminating null byte. */
  for (size_t size = 1; size <= strlen(want); size++) {
    memset(path, 0, sizeof(path));
    strbuf_t buf = STRBUF_CREATE_FIXED(path, size);
    OK(metric_to_filename(&buf, &m) != 0);
  }

  memset(path, 0, sizeof(path));
  strbuf_t buf = STRBUF_CREATE_FIXED(path, strlen(want) + 1);
  CHECK_ZERO(metric_to_filename(&buf, &m));
  EXPECT_EQ_STR(want, path);

  label_set_reset(&m.label);
  label_set_reset(&fam.resource);
  return 0;
}

int main(void) {
  RUN_TEST(metric_to_filename);
  RUN_TEST(metric_to_filename_truncated);

  END_TEST;
}
