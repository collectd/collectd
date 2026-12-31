/**
 * collectd - src/irq_test.c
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

#include "irq.c" /* sic */
#include "plugin_mock.h"
#include "testing.h"

#if !KERNEL_LINUX
#error "This test requires the Linux back end."
#endif

/* Creates a temporary directory with an "interrupts" file of the given
 * content and points the plugin at it via ProcDir. Stores the directory
 * name in "path". */
static int write_fixture(char *path, size_t path_size, char const *content) {
  ssnprintf(path, path_size, "/tmp/irq_test.XXXXXX");
  if (mkdtemp(path) == NULL) {
    return -1;
  }

  char interrupts[PATH_MAX];
  ssnprintf(interrupts, sizeof(interrupts), "%s/interrupts", path);

  FILE *fh = fopen(interrupts, "w");
  if (fh == NULL) {
    return -1;
  }

  int status = (fputs(content, fh) == EOF) ? -1 : 0;
  if (fclose(fh) != 0) {
    status = -1;
  }
  if (status != 0) {
    return status;
  }

  return global_option_set("ProcDir", path, /* from_cli = */ false);
}

static void remove_fixture(char const *path) {
  char interrupts[PATH_MAX];
  ssnprintf(interrupts, sizeof(interrupts), "%s/interrupts", path);
  unlink(interrupts);
  rmdir(path);
}

static int expect_label(metric_t const *m, char const *name, char const *want) {
  if ((name == NULL) || (want == NULL)) {
    /* The case expects this label to be unset. */
    if (name != NULL) {
      EXPECT_EQ_STR(NULL, metric_label_get(m, name));
    }
    return 0;
  }

  EXPECT_EQ_STR(want, metric_label_get(m, name));
  return 0;
} /* int expect_label */

static metric_family_t *dispatched_fam;

static int capture_dispatch(metric_family_t const *fam) {
  dispatched_fam = metric_family_clone(fam);
  if (dispatched_fam == NULL) {
    return errno;
  }
  return 0;
}

DEF_TEST(irq_read) {
  struct want_metric {
    char const *irq;           /* system.interrupt.id */
    char const *cpu;           /* cpu.logical_number */
    char const *device;        /* system.interrupt.device */
    char const *trigger;       /* system.interrupt.trigger */
    char const *kernel_module; /* system.interrupt.kernel_module */
    char const *name;          /* system.interrupt.name */
    counter_t value;
  };

  struct {
    char const *name;
    char const *content;
    char const *selected; /* "Irq" selector, or NULL */
    struct want_metric want[8];
    size_t want_num;
  } cases[] = {
      {
          .name = "typical x86 /proc/interrupts",
          .content = "           CPU0       CPU1\n"
                     "  0:        2574          1   IO-APIC  2-edge  timer\n"
                     "NMI:          0          0   Non-maskable interrupts\n"
                     "ERR:          0          0\n",
          .want =
              {
                  {
                      .irq = "0",
                      .cpu = "0",
                      .device = "IO-APIC",
                      .trigger = "2-edge",
                      .kernel_module = "timer",
                      .value = 2574,
                  },
                  {
                      .irq = "0",
                      .cpu = "1",
                      .device = "IO-APIC",
                      .trigger = "2-edge",
                      .kernel_module = "timer",
                      .value = 1,
                  },
                  {
                      .irq = "NMI",
                      .cpu = "0",
                      .name = "Non-maskable interrupts",
                      .value = 0,
                  },
                  {
                      .irq = "NMI",
                      .cpu = "1",
                      .name = "Non-maskable interrupts",
                      .value = 0,
                  },
                  {.irq = "ERR", .cpu = "0", .value = 0},
                  {.irq = "ERR", .cpu = "1", .value = 0},
              },
          .want_num = 6,
      },
      {
          .name = "value selector",
          .content = "           CPU0       CPU1\n"
                     "  0:        2574          1   IO-APIC  2-edge  timer\n"
                     "  1:      102553     158669   IO-APIC  1-edge  i8042\n",
          .selected = "0",
          .want =
              {
                  {
                      .irq = "0",
                      .cpu = "0",
                      .device = "IO-APIC",
                      .trigger = "2-edge",
                      .kernel_module = "timer",
                      .value = 2574,
                  },
                  {
                      .irq = "0",
                      .cpu = "1",
                      .device = "IO-APIC",
                      .trigger = "2-edge",
                      .kernel_module = "timer",
                      .value = 1,
                  },
              },
          .want_num = 2,
      },
      {
          .name = "unparsable and unrelated lines are skipped",
          .content = "           CPU0       CPU1\n"
                     "  8:          0      foobar   IO-APIC  8-edge  rtc0\n"
                     "no interrupt at all\n"
                     "  9:          1          2\n",
          .want =
              {
                  /* The unparsable counter stops the remaining CPUs of
                   * that line; the ones before it are still reported. */
                  {
                      .irq = "8",
                      .cpu = "0",
                      .device = "IO-APIC",
                      .trigger = "8-edge",
                      .kernel_module = "rtc0",
                      .value = 0,
                  },
                  {.irq = "9", .cpu = "0", .value = 1},
                  {.irq = "9", .cpu = "1", .value = 2},
              },
          .want_num = 3,
      },
  };

  CHECK_ZERO(fake_plugin_dispatch_metric_family(capture_dispatch));

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].name);

    if (cases[i].selected != NULL) {
      CHECK_ZERO(irq_config("Irq", cases[i].selected));
    }

    char proc_root[PATH_MAX];
    CHECK_ZERO(write_fixture(proc_root, sizeof(proc_root), cases[i].content));

    CHECK_ZERO(irq_read());

    /* The family definition is the plugin's public interface. */
    CHECK_NOT_NULL(dispatched_fam);
    EXPECT_EQ_STR("system.interrupt.count", dispatched_fam->name);
    EXPECT_EQ_STR("{interrupt}", dispatched_fam->unit);
    EXPECT_EQ_INT(METRIC_TYPE_COUNTER, dispatched_fam->type);

    EXPECT_EQ_UINT64(cases[i].want_num, dispatched_fam->metric.num);
    for (size_t j = 0; j < cases[i].want_num; j++) {
      struct want_metric const *want = &cases[i].want[j];
      CHECK_NOT_NULL(dispatched_fam->metric.ptr);
      metric_t const *m = dispatched_fam->metric.ptr + j;

      CHECK_ZERO(expect_label(m, irq_label, want->irq));
      CHECK_ZERO(expect_label(m, cpu_label, want->cpu));
      CHECK_ZERO(expect_label(m, device_label, want->device));
      CHECK_ZERO(expect_label(m, trigger_label, want->trigger));
      CHECK_ZERO(expect_label(m, kernel_module_label, want->kernel_module));
      CHECK_ZERO(expect_label(m, name_label, want->name));
      EXPECT_EQ_UINT64(want->value, m->value.counter);
    }

    metric_family_free(dispatched_fam);
    remove_fixture(proc_root);

    if (ignorelist != NULL) {
      ignorelist_free(ignorelist);
      ignorelist = NULL;
    }
  }

  return 0;
} /* DEF_TEST(irq_read) */

int main(void) {
  RUN_TEST(irq_read);

  END_TEST;
}
