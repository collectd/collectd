/**
 *
 * collectd - src/fhcount.c
 * Copyright (c) 2015, Jiri Tyr <jiri.tyr at gmail.com>
 *
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY
 * SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION
 * OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN
 * CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 *
 **/

#include "collectd.h"

#include "plugin.h"
#include "utils/common/common.h"

enum {
  FAM_USAGE,
  FAM_LIMIT,
  FAM_UTILIZATION,
  FAM_MAX,
};

static metric_family_t const fams_template[FAM_MAX] = {
    [FAM_USAGE] =
        {
            .name = "system.file_handle.usage",
            .help = "Number of allocated file handles.",
            .unit = "{file_handle}",
            .type = METRIC_TYPE_UP_DOWN,
        },
    [FAM_LIMIT] =
        {
            .name = "system.file_handle.limit",
            .help = "Maximum number of file handles the kernel can allocate.",
            .unit = "{file_handle}",
            .type = METRIC_TYPE_UP_DOWN,
        },
    [FAM_UTILIZATION] =
        {
            .name = "system.file_handle.utilization",
            .help = "Allocated file handles as a fraction of the limit.",
            .unit = "1",
            .type = METRIC_TYPE_GAUGE,
        },
};

static char const *const state_label = "system.file_handle.state";

static const char *config_keys[] = {"ValuesAbsolute", "ValuesPercentage"};
static int config_keys_num = STATIC_ARRAY_SIZE(config_keys);

static bool values_absolute = true;
static bool values_percentage;

static int fhcount_config(const char *key, const char *value) {
  int ret = -1;

  if (strcasecmp(key, "ValuesAbsolute") == 0) {
    if (IS_TRUE(value)) {
      values_absolute = true;
    } else {
      values_absolute = false;
    }

    ret = 0;
  } else if (strcasecmp(key, "ValuesPercentage") == 0) {
    if (IS_TRUE(value)) {
      values_percentage = true;
    } else {
      values_percentage = false;
    }

    ret = 0;
  }

  return ret;
}

/* fhcount_parse parses the contents of /proc/sys/fs/file-nr and appends
 * metrics to "fams". "absolute" enables the usage and limit families,
 * "percentage" enables the utilization family. "line" is modified. */
static int fhcount_parse(char *line, bool absolute, bool percentage,
                         metric_family_t *fams) {
  /* Expected format: "<allocated> <unused> <maximum>" */
  char *fields[4] = {0};
  int numfields = strsplit(line, fields, STATIC_ARRAY_SIZE(fields));
  if (numfields != 3) {
    ERROR("fhcount plugin: Line doesn't contain 3 fields");
    return EINVAL;
  }

  value_t used = {0};
  value_t unused = {0};
  value_t limit = {0};
  if ((parse_value(fields[0], &used, METRIC_TYPE_UP_DOWN) != 0) ||
      (parse_value(fields[1], &unused, METRIC_TYPE_UP_DOWN) != 0) ||
      (parse_value(fields[2], &limit, METRIC_TYPE_UP_DOWN) != 0)) {
    return EINVAL;
  }

  if (absolute) {
    metric_family_append(&fams[FAM_USAGE], state_label, "used", used, NULL);
    metric_family_append(&fams[FAM_USAGE], state_label, "unused", unused, NULL);
    metric_family_metric_append(&fams[FAM_LIMIT], (metric_t){
                                                      .value = limit,
                                                  });
  }

  if (percentage) {
    double max = (double)limit.up_down;
    metric_family_append(&fams[FAM_UTILIZATION], state_label, "used",
                         (value_t){.gauge = (double)used.up_down / max}, NULL);
    metric_family_append(&fams[FAM_UTILIZATION], state_label, "unused",
                         (value_t){.gauge = (double)unused.up_down / max},
                         NULL);
  }

  return 0;
}

static int fhcount_read(void) {
  char path[PATH_MAX];
  ssnprintf(path, sizeof(path), "%s/sys/fs/file-nr", proc_dir());

  char buffer[64] = {0};
  ssize_t status = read_text_file_contents(path, buffer, sizeof(buffer));
  if (status < 0) {
    ERROR("fhcount plugin: read_text_file_contents(\"%s\") failed: %s", path,
          STRERRNO);
    return -1;
  }

  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  int ret = fhcount_parse(buffer, values_absolute, values_percentage, fams);

  for (size_t i = 0; i < FAM_MAX; i++) {
    int status = plugin_dispatch_metric_family(&fams[i]);
    if (status != 0) {
      ERROR("fhcount plugin: plugin_dispatch_metric_family failed: %s",
            STRERROR(status));
      ret = ret != 0 ? ret : status;
    }

    metric_family_metric_reset(&fams[i]);
  }

  return ret;
}

void module_register(void) {
  plugin_register_config("fhcount", fhcount_config, config_keys,
                         config_keys_num);
  plugin_register_read("fhcount", fhcount_read);
}
