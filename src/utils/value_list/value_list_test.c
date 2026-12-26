/**
 * collectd - src/utils/value_list/value_list_test.c
 * Copyright (C) 2013-2023  Florian octo Forster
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
 *   Florian octo Forster <octo at collectd.org>
 */

#include "testing.h"
#include "utils/common/common.h"
#include "utils/value_list/value_list.h"

DEF_TEST(parse_values) {
  struct {
    char buffer[64];
    int status;
    gauge_t value;
  } cases[] = {
      {"1435044576:42", 0, 42.0}, {"1435044576:42:23", -1, NAN},
      {"1435044576:U", 0, NAN},   {"N:12.3", 0, 12.3},
      {"N:42.0:23", -1, NAN},     {"N:U", 0, NAN},
      {"T:42.0", -1, NAN},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    data_source_t dsrc = {
        .name = "value",
        .type = DS_TYPE_GAUGE,
        .min = 0.0,
        .max = NAN,
    };
    data_set_t ds = {
        .type = "example",
        .ds_num = 1,
        .ds = &dsrc,
    };

    value_t v = {
        .gauge = NAN,
    };
    value_list_t vl = {
        .values = &v,
        .values_len = 1,
        .time = 0,
        .interval = 0,
        .host = "example.com",
        .plugin = "common_test",
        .type = "example",
        .meta = NULL,
    };

    int status = parse_values(cases[i].buffer, &vl, &ds);
    EXPECT_EQ_INT(cases[i].status, status);
    if (status != 0)
      continue;

    EXPECT_EQ_DOUBLE(cases[i].value, vl.values[0].gauge);
  }

  return 0;
}

DEF_TEST(value_list_to_metric_family) {
  struct {
    char const *name;
    char const *type;
    char const *plugin;
    char const *plugin_instance;
    data_source_t ds[2];
    size_t ds_num;
    char const *want_name[2];
    char const *want_direction[2];
  } cases[] = {
      {
          .name = "directional rx/tx type",
          .type = "if_octets",
          .plugin = "interface",
          .plugin_instance = "eth0",
          .ds = {{.name = "rx", .type = DS_TYPE_DERIVE},
                 {.name = "tx", .type = DS_TYPE_DERIVE}},
          .ds_num = 2,
          .want_name = {"collectd.v5.interface.io", "collectd.v5.interface.io"},
          .want_direction = {"rx", "tx"},
      },
      {
          .name = "directional read/write type",
          .type = "disk_octets",
          .plugin = "disk",
          .plugin_instance = "sda",
          .ds = {{.name = "read", .type = DS_TYPE_DERIVE},
                 {.name = "write", .type = DS_TYPE_DERIVE}},
          .ds_num = 2,
          .want_name = {"collectd.v5.disk.io", "collectd.v5.disk.io"},
          .want_direction = {"read", "write"},
      },
      {
          .name = "multi-value type that is not directional",
          .type = "ps_count",
          .plugin = "processes",
          .plugin_instance = "httpd",
          .ds = {{.name = "processes", .type = DS_TYPE_GAUGE},
                 {.name = "threads", .type = DS_TYPE_GAUGE}},
          .ds_num = 2,
          .want_name = {"collectd.v5.ps_count.processes",
                        "collectd.v5.ps_count.threads"},
      },
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].name);

    data_set_t ds = {
        .ds_num = cases[i].ds_num,
        .ds = cases[i].ds,
    };
    sstrncpy(ds.type, cases[i].type, sizeof(ds.type));

    value_t values[2] = {{.derive = 1}, {.derive = 2}};
    value_list_t vl = {
        .values = values,
        .values_len = cases[i].ds_num,
    };
    sstrncpy(vl.plugin, cases[i].plugin, sizeof(vl.plugin));
    sstrncpy(vl.plugin_instance, cases[i].plugin_instance,
             sizeof(vl.plugin_instance));
    sstrncpy(vl.type, cases[i].type, sizeof(vl.type));

    for (size_t j = 0; j < cases[i].ds_num; j++) {
      metric_family_t *fam = plugin_value_list_to_metric_family(&vl, &ds, j);
      CHECK_NOT_NULL(fam);

      EXPECT_EQ_STR(cases[i].want_name[j], fam->name);
      EXPECT_EQ_UINT64(1, fam->metric.num);

      metric_t const *m = fam->metric.ptr;
      OK(m->meta == NULL);
      EXPECT_EQ_STR(cases[i].want_direction[j],
                    metric_label_get(m, "direction"));
      EXPECT_EQ_STR(cases[i].plugin_instance,
                    metric_label_get(m, cases[i].plugin));

      metric_family_free(fam);
    }
  }

  return 0;
}

DEF_TEST(value_list_metadata) {
  data_source_t sources[] = {{.name = "rx", .type = DS_TYPE_DERIVE},
                             {.name = "tx", .type = DS_TYPE_DERIVE}};
  data_set_t ds = {
      .type = "if_octets", .ds_num = STATIC_ARRAY_SIZE(sources), .ds = sources};
  value_t values[] = {{.derive = 1}, {.derive = 2}};
  value_list_t vl = {.plugin = "interface",
                     .type = "if_octets",
                     .values = values,
                     .values_len = STATIC_ARRAY_SIZE(values),
                     .meta = meta_data_create()};
  CHECK_NOT_NULL(vl.meta);
  CHECK_ZERO(meta_data_add_boolean(vl.meta, "network:received", true));
  CHECK_ZERO(meta_data_add_string(vl.meta, "network:username", "alice"));

  metric_family_t *families[STATIC_ARRAY_SIZE(values)];
  for (size_t i = 0; i < vl.values_len; i++) {
    families[i] = plugin_value_list_to_metric_family(&vl, &ds, i);
    CHECK_NOT_NULL(families[i]);
    EXPECT_EQ_UINT64(1, families[i]->metric.num);
    CHECK_NOT_NULL(families[i]->metric.ptr[0].meta);
    OK(families[i]->metric.ptr[0].meta != vl.meta);
  }

  /* Each metric must outlive the input and its sibling. */
  meta_data_destroy(vl.meta);
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(families); i++) {
    meta_data_t *meta = families[i]->metric.ptr[0].meta;
    bool received = false;
    CHECK_ZERO(meta_data_get_boolean(meta, "network:received", &received));
    OK(received);
    char *username = NULL;
    CHECK_ZERO(meta_data_get_string(meta, "network:username", &username));
    EXPECT_EQ_STR("alice", username);
    sfree(username);
    metric_family_free(families[i]);
  }
  return 0;
}

int main(void) {
  RUN_TEST(parse_values);
  RUN_TEST(value_list_to_metric_family);
  RUN_TEST(value_list_metadata);

  END_TEST;
}
