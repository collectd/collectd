/**
 * collectd - src/vmem.c
 * Copyright (C) 2008-2026  Florian octo Forster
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
 **/

#include "collectd.h"

#include "plugin.h"
#include "utils/common/common.h"
#include "utils/strset/strset.h"

#if !KERNEL_LINUX
#error "No applicable input method."
#endif

static const char *config_keys[] = {"Verbose"};
static int config_keys_num = STATIC_ARRAY_SIZE(config_keys);

static bool verbose_output;

static char const *const label_fault_type = "system.paging.fault.type";
static char const *const label_direction = "system.paging.direction";
static char const *const label_item = "system.memory.linux.vmstat.item";
static char const *const label_action = "system.memory.linux.page.action";
static char const *const label_page_type = "system.memory.linux.page.type";
static char const *const label_reclaimer = "system.memory.linux.reclaimer";
static char const *const label_zone = "system.memory.linux.zone";
static char const *const label_flush_type =
    "system.memory.linux.tlb.flush.type";

enum {
  FAM_FAULTS,
  FAM_SWAP_OPS,
  FAM_PAGE_IO,
  FAM_USAGE,
  FAM_HUGEPAGES,
  FAM_ACTIVITY,
  FAM_RECLAIM,
  FAM_TLB_FLUSHES,
  FAM_MAX,
};

static metric_family_t const fams_template[FAM_MAX] = {
    [FAM_FAULTS] =
        {
            .name = "system.paging.faults",
            .help = "Number of page faults",
            .unit = "{fault}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_SWAP_OPS] =
        {
            .name = "system.paging.operations",
            .help = "Number of pages swapped in and out",
            .unit = "{operation}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_PAGE_IO] =
        {
            .name = "system.memory.linux.page.io",
            .help = "Bytes paged in from and out to block devices",
            .unit = "By",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_USAGE] =
        {
            .name = "system.memory.linux.vmstat.usage",
            .help = "Memory accounted to an item of /proc/vmstat. Items "
                    "overlap and must not be summed.",
            .unit = "By",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_HUGEPAGES] =
        {
            .name = "system.memory.linux.vmstat.hugepages",
            .help = "Number of transparent huge pages accounted to an item of "
                    "/proc/vmstat. Items overlap and must not be summed.",
            .unit = "{page}",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_ACTIVITY] =
        {
            .name = "system.memory.linux.page.activity",
            .help = "Bytes worth of pages processed by the virtual memory "
                    "subsystem, by action",
            .unit = "By",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_RECLAIM] =
        {
            .name = "system.memory.linux.page.reclaim",
            .help = "Bytes worth of pages scanned and reclaimed, by page type",
            .unit = "By",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_TLB_FLUSHES] =
        {
            .name = "system.memory.linux.tlb.flushes",
            .help = "Number of TLB flushes",
            .unit = "{flush}",
            .type = METRIC_TYPE_COUNTER,
        },
};

/* The kernel counts minor and major faults together in "pgfault", so both lines
 * are needed before page faults can be reported. */
typedef struct {
  counter_t total;
  counter_t major;
  bool have_total;
  bool have_major;
} vmem_faults_t;

/* Event counters: the number of pages that entered this state, not the
 * number of pages currently in it. */
static char const *const page_events_values[] = {
    "dirtied",
    "written",
    "throttled_written",
    "vmscan_write",
    "vmscan_immediate_reclaim",
    "foll_pin_acquired",
    "foll_pin_released",
};
static strset_t *page_events;

/* The kernel reports these in units of huge pages. */
static char const *const hugepage_items_values[] = {
    "anon_transparent_hugepages",
    "shmem_hugepages",
    "shmem_pmdmapped",
    "file_hugepages",
    "file_pmdmapped",
};
static strset_t *hugepage_items;

static int vmem_config(const char *key, const char *value) {
  if (strcasecmp("Verbose", key) == 0) {
    verbose_output = IS_TRUE(value);
  } else {
    return -1;
  }

  return 0;
} /* int vmem_config */

/* Returns the part of "str" following "prefix", or NULL. */
static char const *vmem_trim_prefix(char const *str, char const *prefix) {
  size_t len = strlen(prefix);
  return (strncmp(str, prefix, len) == 0) ? str + len : NULL;
}

/* Handles the "nr_*" lines of /proc/vmstat. Most of them are the current number
 * of pages in some state, but a few count events. */
static void vmem_append_nr(metric_family_t *fams, char const *item,
                           counter_t value, int64_t pagesize) {
  if (strset_contains(page_events, item)) {
    metric_family_append(&fams[FAM_ACTIVITY], label_action, item,
                         (value_t){.counter = value * pagesize}, NULL);
    return;
  }

  char const *flush_type = vmem_trim_prefix(item, "tlb_");
  if (flush_type != NULL) {
    metric_family_append(&fams[FAM_TLB_FLUSHES], label_flush_type, flush_type,
                         (value_t){.counter = value}, NULL);
    return;
  }

  if (strset_contains(hugepage_items, item)) {
    metric_family_append(&fams[FAM_HUGEPAGES], label_item, item,
                         (value_t){.gauge = (gauge_t)value}, NULL);
    return;
  }

  /* Stack sizes are reported in KiB, everything else in pages. */
  int64_t factor = pagesize;
  if (strcmp(item, "kernel_stack") == 0 ||
      strcmp(item, "shadow_call_stack") == 0) {
    factor = 1024;
  }

  metric_family_append(&fams[FAM_USAGE], label_item, item,
                       (value_t){.gauge = (gauge_t)value * (gauge_t)factor},
                       NULL);
} /* void vmem_append_nr */

/* Handles "pgscan_<suffix>" and "pgsteal_<suffix>". The suffix is a page type
 * ("anon", "file"), a reclaimer ("kswapd", "direct", ...), a zone, or, on old
 * kernels, "<reclaimer>_<zone>". */
static void vmem_append_reclaim(metric_family_t *fams, char const *action,
                                char const *suffix, value_t value) {
  metric_t m = {0};
  metric_label_set(&m, label_action, action);

  if (strcmp(suffix, "anon") == 0 || strcmp(suffix, "file") == 0) {
    metric_family_append(&fams[FAM_RECLAIM], label_page_type, suffix, value,
                         &m);
    metric_reset(&m);
    return;
  }

  static char const *const reclaimers[] = {"kswapd", "direct", "khugepaged",
                                           "proactive"};
  char const *zone = suffix;
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(reclaimers); i++) {
    char const *rest = vmem_trim_prefix(suffix, reclaimers[i]);
    if (rest == NULL || (rest[0] != 0 && rest[0] != '_')) {
      continue;
    }

    metric_label_set(&m, label_reclaimer, reclaimers[i]);
    zone = (rest[0] == '_') ? rest + 1 : NULL;
    break;
  }

  if (zone != NULL) {
    metric_label_set(&m, label_zone, zone);
  }
  m.value = value;
  metric_family_metric_append(&fams[FAM_ACTIVITY], m);
  metric_reset(&m);
} /* void vmem_append_reclaim */

/* Parses one line of /proc/vmstat and appends to "fams". Page fault counters
 * are stored in "faults". "line" is modified. */
static void vmem_parse_line(metric_family_t *fams, char *line, int64_t pagesize,
                            vmem_faults_t *faults) {
  char *fields[4];
  int fields_num = strsplit(line, fields, STATIC_ARRAY_SIZE(fields));
  if (fields_num != 2) {
    return;
  }

  char const *key = fields[0];
  value_t v = {0};
  if (parse_value(fields[1], &v, METRIC_TYPE_COUNTER) != 0) {
    return;
  }

  char const *suffix = NULL;
  if ((suffix = vmem_trim_prefix(key, "nr_")) != NULL) {
    vmem_append_nr(fams, suffix, v.counter, pagesize);
  } else if (strcmp("pgfault", key) == 0) {
    faults->total = v.counter;
    faults->have_total = true;
  } else if (strcmp("pgmajfault", key) == 0) {
    faults->major = v.counter;
    faults->have_major = true;
  } else if (strcmp("pswpin", key) == 0) {
    metric_family_append(&fams[FAM_SWAP_OPS], label_direction, "in", v, NULL);
  } else if (strcmp("pswpout", key) == 0) {
    metric_family_append(&fams[FAM_SWAP_OPS], label_direction, "out", v, NULL);
  } else if (strcmp("pgpgin", key) == 0) {
    /* "pgpgin" and "pgpgout" are in KiB, despite their names. */
    metric_family_append(&fams[FAM_PAGE_IO], label_direction, "in",
                         (value_t){.counter = v.counter * 1024}, NULL);
  } else if (strcmp("pgpgout", key) == 0) {
    metric_family_append(&fams[FAM_PAGE_IO], label_direction, "out",
                         (value_t){.counter = v.counter * 1024}, NULL);
  } else if (!verbose_output) {
    return;
  } else {
    /* All remaining counters are numbers of pages. */
    value_t bytes = {.counter = v.counter * pagesize};

    if ((suffix = vmem_trim_prefix(key, "pgalloc_")) != NULL) {
      metric_t m = {0};
      metric_label_set(&m, label_zone, suffix);
      metric_family_append(&fams[FAM_ACTIVITY], label_action, "alloc", bytes,
                           &m);
      metric_reset(&m);
    } else if ((suffix = vmem_trim_prefix(key, "pgrefill_")) != NULL) {
      metric_t m = {0};
      metric_label_set(&m, label_zone, suffix);
      metric_family_append(&fams[FAM_ACTIVITY], label_action, "refill", bytes,
                           &m);
      metric_reset(&m);
    } else if ((suffix = vmem_trim_prefix(key, "pgsteal_")) != NULL) {
      vmem_append_reclaim(fams, "steal", suffix, bytes);
    } else if ((suffix = vmem_trim_prefix(key, "pgscan_")) != NULL) {
      /* "pgscan_direct_throttle" counts throttling events, not pages. */
      if (strcmp(suffix, "direct_throttle") != 0) {
        vmem_append_reclaim(fams, "scan", suffix, bytes);
      }
    } else if (strcmp("pgrefill", key) == 0) {
      metric_family_append(&fams[FAM_ACTIVITY], label_action, "refill", bytes,
                           NULL);
    } else if (strcmp("pgfree", key) == 0) {
      metric_family_append(&fams[FAM_ACTIVITY], label_action, "free", bytes,
                           NULL);
    } else if (strcmp("pgactivate", key) == 0) {
      metric_family_append(&fams[FAM_ACTIVITY], label_action, "activate", bytes,
                           NULL);
    } else if (strcmp("pgdeactivate", key) == 0) {
      metric_family_append(&fams[FAM_ACTIVITY], label_action, "deactivate",
                           bytes, NULL);
    }
  }
} /* void vmem_parse_line */

static void vmem_append_faults(metric_family_t *fams,
                               vmem_faults_t const *faults) {
  if (!faults->have_total || !faults->have_major) {
    return;
  }

  metric_family_append(&fams[FAM_FAULTS], label_fault_type, "minor",
                       (value_t){.counter = faults->total - faults->major},
                       NULL);
  metric_family_append(&fams[FAM_FAULTS], label_fault_type, "major",
                       (value_t){.counter = faults->major}, NULL);
} /* void vmem_append_faults */

static int vmem_init(void) {
  if (page_events == NULL) {
    page_events = strset_create();
    if (page_events == NULL ||
        strset_add_array(page_events, page_events_values,
                         STATIC_ARRAY_SIZE(page_events_values)) != 0) {
      ERROR("vmem plugin: Failed to initialize the page events set.");
      strset_destroy(page_events);
      page_events = NULL;
      return -1;
    }
  }

  if (hugepage_items == NULL) {
    hugepage_items = strset_create();
    if (hugepage_items == NULL ||
        strset_add_array(hugepage_items, hugepage_items_values,
                         STATIC_ARRAY_SIZE(hugepage_items_values)) != 0) {
      ERROR("vmem plugin: Failed to initialize the hugepage items set.");
      strset_destroy(hugepage_items);
      hugepage_items = NULL;
      return -1;
    }
  }

  return 0;
} /* int vmem_init */

static int vmem_shutdown(void) {
  strset_destroy(page_events);
  page_events = NULL;

  strset_destroy(hugepage_items);
  hugepage_items = NULL;

  return 0;
} /* int vmem_shutdown */

static int vmem_read(void) {
  long pagesize = sysconf(_SC_PAGESIZE);
  if (pagesize <= 0) {
    ERROR("vmem plugin: sysconf(_SC_PAGESIZE) failed: %s", STRERRNO);
    return -1;
  }

  char proc_vmstat[PATH_MAX] = {0};
  ssnprintf(proc_vmstat, sizeof(proc_vmstat), "%s/vmstat", proc_dir());

  FILE *fh = fopen(proc_vmstat, "r");
  if (fh == NULL) {
    ERROR("vmem plugin: fopen(\"%s\") failed: %s", proc_vmstat, STRERRNO);
    return -1;
  }

  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  vmem_faults_t faults = {0};
  char buffer[1024];
  while (fgets(buffer, sizeof(buffer), fh) != NULL) {
    vmem_parse_line(fams, buffer, pagesize, &faults);
  }

  fclose(fh);
  vmem_append_faults(fams, &faults);

  for (size_t i = 0; i < FAM_MAX; i++) {
    int status = plugin_dispatch_metric_family(&fams[i]);
    if (status != 0) {
      ERROR("vmem plugin: plugin_dispatch_metric_family failed: %s",
            STRERROR(status));
    }
    metric_family_metric_reset(&fams[i]);
  }

  return 0;
} /* int vmem_read */

void module_register(void) {
  plugin_register_config("vmem", vmem_config, config_keys, config_keys_num);
  plugin_register_init("vmem", vmem_init);
  plugin_register_read("vmem", vmem_read);
  plugin_register_shutdown("vmem", vmem_shutdown);
} /* void module_register */
