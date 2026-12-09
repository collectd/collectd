/**
 * collectd - src/swap.c
 * Copyright (C) 2005-2024  Florian octo Forster
 * Copyright (C) 2009       Stefan Völkel
 * Copyright (C) 2009       Manuel Sanmartin
 * Copyright (C) 2010       Aurélien Reynaud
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
 *   Manuel Sanmartin
 *   Aurélien Reynaud <collectd at wattapower.net>
 **/

#if HAVE_CONFIG_H
#include "config.h"
#undef HAVE_CONFIG_H
#endif
/* avoid swap.h error "Cannot use swapctl in the large files compilation
 * environment" */
#if HAVE_SYS_SWAP_H && !defined(_LP64) && _FILE_OFFSET_BITS == 64
#undef _FILE_OFFSET_BITS
#undef _LARGEFILE64_SOURCE
#endif

#include "collectd.h"

#include "plugin.h"
#include "utils/common/common.h"

#if HAVE_SYS_SWAP_H
#include <sys/swap.h>
#endif
#if HAVE_VM_ANON_H
#include <vm/anon.h>
#endif
#if HAVE_SYS_PARAM_H
#include <sys/param.h>
#endif
#if (defined(HAVE_SYS_SYSCTL_H) && defined(HAVE_SYSCTLBYNAME)) ||              \
    defined(__OpenBSD__)
/* implies BSD variant */
#include <sys/sysctl.h>
#endif
#if HAVE_SYS_DKSTAT_H
#include <sys/dkstat.h>
#endif
#if HAVE_KVM_H
#include <kvm.h>
#endif

#if HAVE_STATGRAB_H
#include <statgrab.h>
#endif

#if HAVE_PERFSTAT
#include <libperfstat.h>
#include <sys/protosw.h>
#endif

#undef MAX
#define MAX(x, y) ((x) > (y) ? (x) : (y))

#if KERNEL_LINUX
#define SWAP_HAVE_REPORT_BY_DEVICE 1
static derive_t pagesize;
static bool report_bytes;
static bool report_by_device;
/* #endif KERNEL_LINUX */

#elif HAVE_SWAPCTL && (HAVE_SWAPCTL_TWO_ARGS || HAVE_SWAPCTL_THREE_ARGS)
#define SWAP_HAVE_REPORT_BY_DEVICE 1
static derive_t pagesize;
#if KERNEL_NETBSD
static _Bool report_bytes = 0;
#endif
static bool report_by_device;
/* #endif HAVE_SWAPCTL && HAVE_SWAPCTL_TWO_ARGS */

#elif HAVE_SWAPCTL && HAVE_SWAPCTL_THREE_ARGS
/* No global variables */
/* #endif HAVE_SWAPCTL && HAVE_SWAPCTL_THREE_ARGS */

#elif defined(VM_SWAPUSAGE)
/* No global variables */
/* #endif defined(VM_SWAPUSAGE) */

#elif HAVE_LIBKVM_GETSWAPINFO
static kvm_t *kvm_obj;
int kvm_pagesize;
/* #endif HAVE_LIBKVM_GETSWAPINFO */

#elif HAVE_LIBSTATGRAB
/* No global variables */
/* #endif HAVE_LIBSTATGRAB */

#elif HAVE_PERFSTAT
static int pagesize;
/*# endif HAVE_PERFSTAT */

#else
#error "No applicable input method."
#endif /* HAVE_LIBSTATGRAB */

static bool report_usage = true;
static bool report_utilization;
static bool report_io = true;

static char const *const label_device = "system.device";
static char const *const label_state = "system.paging.state";

static char const *const state_free = "free";
static char const *const state_used = "used";

enum {
  FAM_SWAP_USAGE = 0,
  FAM_SWAP_UTILIZATION,
  FAM_SWAP_FAULTS,
  FAM_SWAP_OPS,
  FAM_SWAP_IO,
  FAM_SWAP_MAX,
};

static int swap_config(oconfig_item_t *ci) /* {{{ */
{
  for (int i = 0; i < ci->children_num; i++) {
    oconfig_item_t *child = ci->children + i;
    if (strcasecmp("ReportBytes", child->key) == 0)
#if KERNEL_LINUX || KERNEL_NETBSD
      cf_util_get_boolean(child, &report_bytes);
#else
      WARNING("swap plugin: The \"ReportBytes\" option "
              "is only valid under Linux and NetBSD. "
              "The option is going to be ignored.");
#endif
    else if (strcasecmp("ReportByDevice", child->key) == 0)
#if SWAP_HAVE_REPORT_BY_DEVICE
      cf_util_get_boolean(child, &report_by_device);
#else
      WARNING("swap plugin: The \"ReportByDevice\" option "
              "is not supported on this platform. "
              "The option is going to be ignored.");
#endif /* SWAP_HAVE_REPORT_BY_DEVICE */
    /* ValuesAbsolute and ValuesPercentage are for collectd 5 compatibility. */
    else if (strcasecmp("ReportUsage", child->key) == 0 ||
             strcasecmp("ValuesAbsolute", child->key) == 0)
      cf_util_get_boolean(child, &report_usage);
    else if (strcasecmp("ReportUtilization", child->key) == 0 ||
             strcasecmp("ValuesPercentage", child->key) == 0)
      cf_util_get_boolean(child, &report_utilization);
    else if (strcasecmp("ReportIO", child->key) == 0)
      cf_util_get_boolean(child, &report_io);
    else
      WARNING("swap plugin: Unknown config option: \"%s\"", child->key);
  }

  return 0;
} /* }}} int swap_config */

static int swap_init(void) /* {{{ */
{
#if KERNEL_LINUX
  pagesize = (derive_t)sysconf(_SC_PAGESIZE);
  /* #endif KERNEL_LINUX */

#elif HAVE_SWAPCTL && (HAVE_SWAPCTL_TWO_ARGS || HAVE_SWAPCTL_THREE_ARGS)
  /* getpagesize(3C) tells me this does not fail.. */
  pagesize = (derive_t)getpagesize();
  /* #endif HAVE_SWAPCTL */

#elif defined(VM_SWAPUSAGE)
  /* No init stuff */
  /* #endif defined(VM_SWAPUSAGE) */

#elif HAVE_LIBKVM_GETSWAPINFO
  char errbuf[_POSIX2_LINE_MAX];

  if (kvm_obj != NULL) {
    kvm_close(kvm_obj);
    kvm_obj = NULL;
  }

  kvm_pagesize = getpagesize();

  kvm_obj = kvm_openfiles(NULL, "/dev/null", NULL, O_RDONLY, errbuf);

  if (kvm_obj == NULL) {
    ERROR("swap plugin: kvm_openfiles failed, %s", errbuf);
    return -1;
  }
  /* #endif HAVE_LIBKVM_GETSWAPINFO */

#elif HAVE_LIBSTATGRAB
  /* No init stuff */
  /* #endif HAVE_LIBSTATGRAB */

#elif HAVE_PERFSTAT
  pagesize = getpagesize();
#endif /* HAVE_PERFSTAT */

  return 0;
} /* }}} int swap_init */

static void swap_append_usage3(metric_family_t *fams, char const *device,
                               gauge_t total, gauge_t used, gauge_t free,
                               char const *other_name, gauge_t other) {
  metric_family_t *fam_usage = &fams[FAM_SWAP_USAGE];
  metric_family_t *fam_utilization = &fams[FAM_SWAP_UTILIZATION];

  metric_t m = {0};
  if (device != NULL) {
    metric_label_set(&m, label_device, device);
  }

  bool have_other = (other_name != NULL) && !isnan(other);

  if (report_usage) {
    if (have_other) {
      metric_family_append(fam_usage, label_state, other_name,
                           (value_t){.gauge = other}, &m);
    }

    metric_family_append(fam_usage, label_state, state_used,
                         (value_t){.gauge = used}, &m);
    metric_family_append(fam_usage, label_state, state_free,
                         (value_t){.gauge = free}, &m);
  }

  if (report_utilization) {
    if (have_other) {
      metric_family_append(fam_utilization, label_state, other_name,
                           (value_t){.gauge = other / total}, &m);
    }

    metric_family_append(fam_utilization, label_state, state_used,
                         (value_t){.gauge = used / total}, &m);
    metric_family_append(fam_utilization, label_state, state_free,
                         (value_t){.gauge = free / total}, &m);
  }

  metric_reset(&m);
} /* void swap_append_usage3 */

static void swap_append_usage(metric_family_t *fams, char *device,
                              gauge_t total, gauge_t used, gauge_t free) {
  swap_append_usage3(fams, device, total, used, free, NULL, NAN);
}

#if KERNEL_LINUX || HAVE_PERFSTAT || KERNEL_NETBSD
static char const *const label_direction = "system.paging.direction";

static char const *const direction_in = "in";
static char const *const direction_out = "out";

static void swap_append_io(metric_family_t *fams, char const *direction,
                           counter_t c, derive_t pagesize) {
  if (report_io && !report_bytes) {
    metric_family_append(&fams[FAM_SWAP_OPS], label_direction, direction,
                         (value_t){.counter = c}, NULL);
  }
  if (report_io && report_bytes) {
    metric_family_append(&fams[FAM_SWAP_IO], label_direction, direction,
                         (value_t){.counter = c * pagesize}, NULL);
  }
} /* void swap_append_io */
#endif

#if KERNEL_LINUX
static int swap_read_separate(metric_family_t *fams) /* {{{ */
{
  FILE *fh;
  char buffer[1024];

  char proc_swaps[PATH_MAX] = {0};
  ssnprintf(proc_swaps, sizeof(proc_swaps), "%s/swaps", proc_dir());

  fh = fopen(proc_swaps, "r");
  if (fh == NULL) {
    WARNING("swap plugin: fopen(\"%s\") failed: %s", proc_swaps, STRERRNO);
    return -1;
  }

  while (fgets(buffer, sizeof(buffer), fh) != NULL) {
    char *fields[8];
    int numfields;
    char *endptr;

    char path[PATH_MAX];
    gauge_t total;
    gauge_t used;

    numfields = strsplit(buffer, fields, STATIC_ARRAY_SIZE(fields));
    if (numfields != 5)
      continue;

    sstrncpy(path, fields[0], sizeof(path));

    errno = 0;
    endptr = NULL;
    total = strtod(fields[2], &endptr);
    if ((endptr == fields[2]) || (errno != 0))
      continue;

    errno = 0;
    endptr = NULL;
    used = strtod(fields[3], &endptr);
    if ((endptr == fields[3]) || (errno != 0))
      continue;

    if (total < used)
      continue;

    swap_append_usage(fams, path, total * 1024.0, used * 1024.0,
                      (total - used) * 1024.0);
  }

  fclose(fh);

  return 0;
} /* }}} int swap_read_separate */

static int swap_read_combined(metric_family_t *fams) /* {{{ */
{
  FILE *fh;
  char buffer[1024];

  gauge_t swap_used = NAN;
  gauge_t swap_cached = NAN;
  gauge_t swap_free = NAN;
  gauge_t swap_total = NAN;

  char proc_meminfo[PATH_MAX] = {0};
  ssnprintf(proc_meminfo, sizeof(proc_meminfo), "%s/meminfo", proc_dir());

  fh = fopen(proc_meminfo, "r");
  if (fh == NULL) {
    WARNING("swap plugin: fopen(\"%s\") failed: %s", proc_meminfo, STRERRNO);
    return -1;
  }

  while (fgets(buffer, sizeof(buffer), fh) != NULL) {
    char *fields[8];
    int numfields;

    numfields = strsplit(buffer, fields, STATIC_ARRAY_SIZE(fields));
    if (numfields < 2)
      continue;

    if (strcasecmp(fields[0], "SwapTotal:") == 0)
      strtogauge(fields[1], &swap_total);
    else if (strcasecmp(fields[0], "SwapFree:") == 0)
      strtogauge(fields[1], &swap_free);
    else if (strcasecmp(fields[0], "SwapCached:") == 0)
      strtogauge(fields[1], &swap_cached);
  }

  fclose(fh);

  if (isnan(swap_total) || isnan(swap_free))
    return ENOENT;

  /* Some systems, OpenVZ for example, don't provide SwapCached. */
  if (isnan(swap_cached))
    swap_used = swap_total - swap_free;
  else
    swap_used = swap_total - (swap_free + swap_cached);
  assert(!isnan(swap_used));

  if (swap_used < 0.0)
    return EINVAL;

  swap_append_usage3(fams, NULL, swap_total * 1024.0, swap_used * 1024.0,
                     swap_free * 1024.0, "cached", swap_cached * 1024.0);

  return 0;
} /* }}} int swap_read_combined */

static int swap_read_vmstat(metric_family_t *fams) /* {{{ */
{
  char proc_vmstat[PATH_MAX] = {0};
  ssnprintf(proc_vmstat, sizeof(proc_vmstat), "%s/vmstat", proc_dir());

  FILE *fh = fopen(proc_vmstat, "r");
  if (fh == NULL) {
    WARNING("swap: fopen(\"%s\"): %s", proc_vmstat, STRERRNO);
    return -1;
  }

  char buffer[1024];
  while (fgets(buffer, sizeof(buffer), fh) != NULL) {
    char *fields[8];
    int numfields = strsplit(buffer, fields, STATIC_ARRAY_SIZE(fields));

    if (numfields != 2)
      continue;

    value_t v = {0};
    int err = parse_value(fields[1], &v, METRIC_TYPE_COUNTER);
    if (err) {
      WARNING("swap plugin: Parsing \"%s\" failed.", fields[1]);
      continue;
    }

    if (strcasecmp("pswpin", fields[0]) == 0) {
      swap_append_io(fams, direction_in, v.counter, pagesize);
    } else if (strcasecmp("pswpout", fields[0]) == 0) {
      swap_append_io(fams, direction_out, v.counter, pagesize);
    } else if (strcasecmp("pgfault", fields[0]) == 0) {
      metric_family_append(&fams[FAM_SWAP_FAULTS], "system.paging.type",
                           "minor", v, NULL);
    } else if (strcasecmp("pgmajfault", fields[0]) == 0) {
      metric_family_append(&fams[FAM_SWAP_FAULTS], "system.paging.type",
                           "major", v, NULL);
    }
  } /* while (fgets) */

  fclose(fh);

  return 0;
} /* }}} int swap_read_vmstat */

static int swap_read_fam(metric_family_t *fams) /* {{{ */
{
  if (report_by_device)
    swap_read_separate(fams);
  else
    swap_read_combined(fams);

  swap_read_vmstat(fams);

  return 0;
} /* }}} int swap_read_fam */
/* #endif KERNEL_LINUX */

/*
 * Under Solaris, two mechanisms can be used to read swap statistics, swapctl
 * and kstat. The former reads physical space used on a device, the latter
 * reports the view from the virtual memory system. It was decided that the
 * kstat-based information should be moved to the "vmem" plugin, but nobody
 * with enough Solaris experience was available at that time to do this. The
 * code below is still there for your reference but it won't be activated in
 * *this* plugin again. --octo
 */
#elif 0 && HAVE_LIBKSTAT
/* kstat-based read function */
static int swap_read_kstat(metric_family_t *fams) /* {{{ */
{
  gauge_t swap_alloc;
  gauge_t swap_resv;
  gauge_t swap_avail;

  struct anoninfo ai;

  if (swapctl(SC_AINFO, &ai) == -1) {
    ERROR("swap plugin: swapctl failed: %s", STRERRNO);
    return -1;
  }

  /*
   * Calculations from:
   * http://cvs.opensolaris.org/source/xref/on/usr/src/cmd/swap/swap.c
   * Also see:
   * http://www.itworld.com/Comp/2377/UIR980701perf/ (outdated?)
   * /usr/include/vm/anon.h
   *
   * In short, swap -s shows: allocated + reserved = used, available
   *
   * However, Solaris does not allow to allocated/reserved more than the
   * available swap (physical memory + disk swap), so the pedant may
   * prefer: allocated + unallocated = reserved, available
   *
   * We map the above to: used + resv = n/a, free
   *
   * Does your brain hurt yet?  - Christophe Kalt
   *
   * Oh, and in case you wonder,
   * swap_alloc = pagesize * ( ai.ani_max - ai.ani_free );
   * can suffer from a 32bit overflow.
   */
  swap_alloc = (gauge_t)((ai.ani_max - ai.ani_free) * pagesize);
  swap_resv = (gauge_t)((ai.ani_resv + ai.ani_free - ai.ani_max) * pagesize);
  swap_avail = (gauge_t)((ai.ani_max - ai.ani_resv) * pagesize);

  swap_append_usage3(fams, NULL, (swap_alloc + swap_resv + swap_avail),
                     swap_alloc, swap_avail, "reserved", swap_resv);

  return 0;
} /* }}} int swap_read_kstat */
  /* #endif 0 && HAVE_LIBKSTAT */

#elif HAVE_SWAPCTL && HAVE_SWAPCTL_TWO_ARGS
/* swapctl-based read function */
static int swap_read_fam(metric_family_t *fams) /* {{{ */
{
  swaptbl_t *s;
  char *s_paths;
  int swap_num;
  int status;

  gauge_t avail = 0;
  gauge_t total = 0;

  swap_num = swapctl(SC_GETNSWP, NULL);
  if (swap_num < 0) {
    ERROR("swap plugin: swapctl (SC_GETNSWP) failed with status %i.", swap_num);
    return -1;
  } else if (swap_num == 0)
    return 0;

  /* Allocate and initialize the swaptbl_t structure */
  s = malloc(swap_num * sizeof(swapent_t) + sizeof(struct swaptable));
  if (s == NULL) {
    ERROR("swap plugin: malloc failed.");
    return -1;
  }

  /* Memory to store the path names. We only use these paths when the
   * separate option has been configured, but it's easier to just
   * allocate enough memory in any case. */
  s_paths = calloc(swap_num, PATH_MAX);
  if (s_paths == NULL) {
    ERROR("swap plugin: calloc failed.");
    sfree(s);
    return -1;
  }
  for (int i = 0; i < swap_num; i++)
    s->swt_ent[i].ste_path = s_paths + (i * PATH_MAX);
  s->swt_n = swap_num;

  status = swapctl(SC_LIST, s);
  if (status < 0) {
    ERROR("swap plugin: swapctl (SC_LIST) failed: %s", STRERRNO);
    sfree(s_paths);
    sfree(s);
    return -1;
  } else if (swap_num < status) {
    /* more elements returned than requested */
    ERROR("swap plugin: I allocated memory for %i structure%s, "
          "but swapctl(2) claims to have returned %i. "
          "I'm confused and will give up.",
          swap_num, (swap_num == 1) ? "" : "s", status);
    sfree(s_paths);
    sfree(s);
    return -1;
  } else if (swap_num > status)
    /* less elements returned than requested */
    swap_num = status;

  for (int i = 0; i < swap_num; i++) {
    char path[PATH_MAX];
    gauge_t this_total;
    gauge_t this_avail;

    if ((s->swt_ent[i].ste_flags & ST_INDEL) != 0)
      continue;

    this_total = (gauge_t)(s->swt_ent[i].ste_pages * pagesize);
    this_avail = (gauge_t)(s->swt_ent[i].ste_free * pagesize);

    /* Shortcut for the "combined" setting (default) */
    if (!report_by_device) {
      avail += this_avail;
      total += this_total;
      continue;
    }

    sstrncpy(path, s->swt_ent[i].ste_path, sizeof(path));

    swap_append_usage(fams, path, this_total, this_total - this_avail,
                      this_avail);
  } /* for (swap_num) */

  if (total < avail) {
    ERROR(
        "swap plugin: Total swap space (%g) is less than free swap space (%g).",
        total, avail);
    sfree(s_paths);
    sfree(s);
    return -1;
  }

  /* If the "separate" option was specified (report_by_device == true) all
   * values have already been dispatched from within the loop. */
  if (!report_by_device) {
    swap_append_usage(fams, NULL, total, total - avail, avail);
  }

  sfree(s_paths);
  sfree(s);
  return 0;
} /* }}} int swap_read_fam */
  /* #endif HAVE_SWAPCTL && HAVE_SWAPCTL_TWO_ARGS */

#elif HAVE_SWAPCTL && HAVE_SWAPCTL_THREE_ARGS
#if KERNEL_NETBSD
#include <uvm/uvm_extern.h>

static int swap_read_io(metric_family_t *fams) /* {{{ */
{
  static int uvmexp_mib[] = {CTL_VM, VM_UVMEXP2};
  struct uvmexp_sysctl uvmexp;

  size_t ssize = sizeof(uvmexp);
  memset(&uvmexp, 0, ssize);
  if (sysctl(uvmexp_mib, __arraycount(uvmexp_mib), &uvmexp, &ssize, NULL, 0) ==
      -1) {
    char errbuf[1024];
    WARNING("swap: sysctl for uvmexp failed: %s",
            sstrerror(errno, errbuf, sizeof(errbuf)));
    return (-1);
  }

  counter_t swap_in = uvmexp.pgswapin;
  counter_t swap_out = uvmexp.pgswapout;

  swap_append_io(fams, direction_in, swap_in, pagesize);
  swap_append_io(fams, direction_out, swap_out, pagesize);

  return (0);
} /* }}} */
#endif

static int swap_read_fam(metric_family_t *fams) /* {{{ */
{
  struct swapent *swap_entries;
  int swap_num;
  int status;

  gauge_t used = 0;
  gauge_t total = 0;

  swap_num = swapctl(SWAP_NSWAP, NULL, 0);
  if (swap_num < 0) {
    ERROR("swap plugin: swapctl (SWAP_NSWAP) failed with status %i.", swap_num);
    return -1;
  } else if (swap_num == 0)
    return 0;

  swap_entries = calloc(swap_num, sizeof(*swap_entries));
  if (swap_entries == NULL) {
    ERROR("swap plugin: calloc failed.");
    return -1;
  }

  status = swapctl(SWAP_STATS, swap_entries, swap_num);
  if (status != swap_num) {
    ERROR("swap plugin: swapctl (SWAP_STATS) failed with status %i.", status);
    sfree(swap_entries);
    return -1;
  }

#if defined(DEV_BSIZE) && (DEV_BSIZE > 0)
#define C_SWAP_BLOCK_SIZE ((gauge_t)DEV_BSIZE)
#else
#define C_SWAP_BLOCK_SIZE 512.0
#endif

  /* TODO: Report per-device stats. The path name is available from
   * swap_entries[i].se_path */
  for (int i = 0; i < swap_num; i++) {
    char path[PATH_MAX];
    gauge_t this_used;
    gauge_t this_total;

    if ((swap_entries[i].se_flags & SWF_ENABLE) == 0)
      continue;

    this_used = ((gauge_t)swap_entries[i].se_inuse) * C_SWAP_BLOCK_SIZE;
    this_total = ((gauge_t)swap_entries[i].se_nblks) * C_SWAP_BLOCK_SIZE;

    /* Shortcut for the "combined" setting (default) */
    if (!report_by_device) {
      used += this_used;
      total += this_total;
      continue;
    }

    sstrncpy(path, swap_entries[i].se_path, sizeof(path));

    swap_append_usage(fams, path, this_total, this_used,
                      this_total - this_used);
  } /* for (swap_num) */

  if (total < used) {
    ERROR(
        "swap plugin: Total swap space (%g) is less than used swap space (%g).",
        total, used);
    sfree(swap_entries);
    return -1;
  }

  /* If the "separate" option was specified (report_by_device == 1), all
   * values have already been dispatched from within the loop. */
  if (!report_by_device) {
    swap_append_usage(fams, NULL, total, used, total - used);
  }

  sfree(swap_entries);
#if KERNEL_NETBSD
  swap_read_io(fams);
#endif
  return 0;
} /* }}} int swap_read_fam */
  /* #endif HAVE_SWAPCTL && HAVE_SWAPCTL_THREE_ARGS */

#elif defined(VM_SWAPUSAGE)
static int swap_read_fam(metric_family_t *fams) /* {{{ */
{
  int mib[3];
  size_t mib_len;
  struct xsw_usage sw_usage;
  size_t sw_usage_len;

  mib_len = 2;
  mib[0] = CTL_VM;
  mib[1] = VM_SWAPUSAGE;

  sw_usage_len = sizeof(struct xsw_usage);

  if (sysctl(mib, mib_len, &sw_usage, &sw_usage_len, NULL, 0) != 0)
    return -1;

  /* The returned values are bytes. */
  swap_append_usage(fams, NULL, (gauge_t)sw_usage.xsu_total,
                    (gauge_t)sw_usage.xsu_used, (gauge_t)sw_usage.xsu_avail);

  return 0;
} /* }}} int swap_read_fam */
  /* #endif VM_SWAPUSAGE */

#elif HAVE_LIBKVM_GETSWAPINFO
static int swap_read_fam(metric_family_t *fams) /* {{{ */
{
  struct kvm_swap data_s;
  int status;

  if (kvm_obj == NULL)
    return -1;

  /* only one structure => only get the grand total, no details */
  status = kvm_getswapinfo(kvm_obj, &data_s, 1, 0);
  if (status == -1)
    return -1;

  gauge_t total = (gauge_t)data_s.ksw_total;
  gauge_t used = (gauge_t)data_s.ksw_used;

  total *= (gauge_t)kvm_pagesize;
  used *= (gauge_t)kvm_pagesize;

  swap_append_usage(fams, NULL, total, used, total - used);

  return 0;
} /* }}} int swap_read_fam */
  /* #endif HAVE_LIBKVM_GETSWAPINFO */

#elif HAVE_LIBSTATGRAB
static int swap_read_fam(metric_family_t *fams) /* {{{ */
{
  sg_swap_stats *swap;

  swap = sg_get_swap_stats();
  if (swap == NULL)
    return -1;

  swap_append_usage(fams, NULL, (gauge_t)swap->total, (gauge_t)swap->used,
                    (gauge_t)swap->free);

  return 0;
} /* }}} int swap_read_fam */
  /* #endif  HAVE_LIBSTATGRAB */

#elif HAVE_PERFSTAT
static int swap_read_fam(metric_family_t *fams) /* {{{ */
{
  perfstat_memory_total_t pmemory = {0};

  int status =
      perfstat_memory_total(NULL, &pmemory, sizeof(perfstat_memory_total_t), 1);
  if (status < 0) {
    WARNING("swap plugin: perfstat_memory_total failed: %s", STRERRNO);
    return -1;
  }

  gauge_t total = (gauge_t)(pmemory.pgsp_total * pagesize);
  gauge_t free = (gauge_t)(pmemory.pgsp_free * pagesize);
  gauge_t reserved = (gauge_t)(pmemory.pgsp_rsvd * pagesize);

  swap_append_usage3(fams, NULL, total, total - free, free, "reserved",
                     reserved);

  counter_t swap_in = pmemory.pgspins;
  counter_t swap_out = pmemory.pgspouts;

  swap_append_io(fams, direction_in, swap_in, pagesize);
  swap_append_io(fams, direction_out, swap_out, pagesize);

  return 0;
} /* }}} int swap_read_fam */
#endif /* HAVE_PERFSTAT */

static int swap_read(void) {
  metric_family_t fams[] = {
      [FAM_SWAP_USAGE] =
          {
              .name = "system.paging.usage",
              .help = "Unix swap usage",
              .unit = "By",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_SWAP_UTILIZATION] =
          {
              .name = "system.paging.utilization",
              .help = "Unix swap utilization",
              .unit = "1",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_SWAP_FAULTS] =
          {
              .name = "system.paging.faults",
              .help = "Number of page faults",
              .unit = "{fault}",
              .type = METRIC_TYPE_COUNTER,
          },
      [FAM_SWAP_OPS] =
          {
              /* used when report_io && !report_bytes */
              .name = "system.paging.operations",
              .unit = "{operation}",
              .type = METRIC_TYPE_COUNTER,
          },
      [FAM_SWAP_IO] =
          {
              /* used when report_io && report_bytes */
              .name = "system.paging.io",
              .unit = "By",
              .type = METRIC_TYPE_COUNTER,
          },
  };

  int status = swap_read_fam(fams);
  if (status != 0) {
    return status;
  }

  for (int i = 0; i < FAM_SWAP_MAX; i++) {
    metric_family_t *fam = &fams[i];
    int status = plugin_dispatch_metric_family(fam);
    if (status != 0) {
      ERROR("swap plugin: plugin_dispatch_metric_family failed: %s",
            STRERROR(status));
    }
    metric_family_metric_reset(fam);
  }

  return 0;
}

void module_register(void) {
  plugin_register_complex_config("swap", swap_config);
  plugin_register_init("swap", swap_init);
  plugin_register_read("swap", swap_read);
} /* void module_register */
