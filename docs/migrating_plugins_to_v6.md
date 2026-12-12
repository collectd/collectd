# Migrating plugins from the v5 to the v6 API

This guide shows you how to port a *collectd* plugin from the v5 plugin API,
built around `value_list_t`, to the v6 API, built around `metric_family_t`.

It is written for developers and users who want to migrate a plugin that
matters to them, and for the coding agents that help them. You should be
comfortable reading C and building *collectd* from source.

The guide is organized as **what** changes, **why** you should migrate, and
**how** to migrate read and write plugins step by step. A checklist at the end
summarizes the steps.

## What changes

The v5 API identifies every value by a five-part identifier and describes
its type indirectly through `types.db`. The v6 API follows the
[OpenTelemetry data model](https://opentelemetry.io/docs/specs/otel/metrics/data-model/):
each *metric family* has a name, a unit, a type, and a list of *metrics* that
differ only by their *labels*.

| Concept           | v5 API                                         | v6 API                                                  |
| ----------------- | ---------------------------------------------- | ------------------------------------------------------- |
| Unit of dispatch  | `value_list_t`: one identifier, n values        | `metric_family_t`: one name, n metrics                  |
| Identity          | `host/plugin-plugin_instance/type-type_instance` | resource attributes + family name + labels              |
| Type and unit     | looked up in `types.db` by `type`              | `fam.type` and `fam.unit`, set by the plugin            |
| Values per entry  | one per data source of the type                | exactly one per `metric_t`                              |
| Dispatch function | `plugin_dispatch_values()`                     | `plugin_dispatch_metric_family()`                       |
| Write callback    | `int (*)(data_set_t const *, value_list_t const *, user_data_t *)` | `int (*)(metric_family_t const *, user_data_t *)` |

The relevant declarations are in
[`src/daemon/metric.h`](../src/daemon/metric.h) and
[`src/daemon/plugin.h`](../src/daemon/plugin.h).

### Metric types

The v6 API has five metric types. Each type corresponds to exactly one member
of the `value_t` union:

| Type                     | Meaning                                                  | `value_t` member |
| ------------------------ | -------------------------------------------------------- | ---------------- |
| `METRIC_TYPE_GAUGE`      | A value that cannot meaningfully be summed, e.g. a temperature or a ratio | `.gauge` (`double`) |
| `METRIC_TYPE_UP_DOWN`    | An integer amount that can go up and down and be summed, e.g. bytes in use | `.up_down` (`int64_t`) |
| `METRIC_TYPE_UP_DOWN_FP` | Like `UP_DOWN`, but fractional                           | `.up_down_fp` (`double`) |
| `METRIC_TYPE_COUNTER`    | A monotonically increasing integer, e.g. bytes sent      | `.counter` (`uint64_t`) |
| `METRIC_TYPE_COUNTER_FP` | A monotonically increasing fractional value, e.g. CPU seconds | `.counter_fp` (`double`) |

## Why migrate

- **Self-describing metrics.** A v6 metric carries its own name, unit, type,
  and help text. Consumers no longer need `types.db` to interpret it.
- **Standard names.** v6 plugins use the
  [OpenTelemetry semantic conventions](https://opentelemetry.io/docs/specs/semconv/),
  so dashboards and alerts built for other OpenTelemetry sources work with
  *collectd* data.
- **Richer identity.** Labels replace the fixed `plugin_instance` and
  `type_instance` fields, so a metric can carry as many dimensions as it needs.
- **Testability.** The v6 data structures are plain values that you can
  build and inspect in unit tests.

### The compatibility shim is a stopgap

v6 still provides `plugin_dispatch_values()` and `value_list_t` in
[`src/utils/value_list/value_list.h`](../src/utils/value_list/value_list.h).
The shim converts each data source of a value list into its own metric
family. The results are generic:

- Names follow the pattern `collectd.v5.<type>` or
  `collectd.v5.<type>.<data source>`, not the semantic conventions.
- `GAUGE` values become `UP_DOWN_FP`, whether or not they can be summed.
  `DERIVE` and `COUNTER` values become `COUNTER`.
- `plugin_instance` and `type_instance` become labels named after the plugin
  or `type`, and no unit or help text is set.

Use the shim to keep an unported plugin working, not as a migration target.
Plan a full migration for every plugin you rely on.

## How to migrate a read plugin

The steps below use short excerpts from the *cpu*, *memory*, *disk*,
*interface*, and *load* plugins. Compare the files on the `main` branch with
the same files on the `collectd-5.12` branch to see complete before-and-after
versions.

### Step 1: Inventory what the plugin reports

List every `plugin_dispatch_values()` and `plugin_dispatch_multivalue()` call.
For each call, write down:

- the `type`, and its data sources and their types from `src/types.db`;
- what `plugin_instance` and `type_instance` hold;
- the unit of the values (bytes, kibibytes, milliseconds, pages, …).

For example, the v5 *load* plugin dispatches one value list of type `load`,
which has three `GAUGE` data sources: `shortterm`, `midterm`, and `longterm`.

### Step 2: Choose names, units, and types

Look up each metric in the
[OpenTelemetry semantic conventions](https://opentelemetry.io/docs/specs/semconv/).
For host metrics, start with the
[system metrics](https://opentelemetry.io/docs/specs/semconv/system/system-metrics/).

- **If a semantic convention exists**, use its name, unit, instrument type,
  and attribute names exactly. For example, *memory* reports
  `system.memory.usage` in `By` with the label `system.memory.state`.
- **If no convention exists**, follow the
  [naming rules](https://opentelemetry.io/docs/specs/semconv/general/naming/):
  dotted lowercase names, a namespace that groups related metrics, and units
  in [UCUM](https://ucum.org/) notation (`By`, `s`, `1`, `{packet}`). For
  example, the *buddyinfo* plugin reports `system.memory.linux.buddy.free` in
  `{block}`.

Choose the metric type by what the value means, not by its v5 data source
type:

| v5 data source type  | What the value means                      | v6 type                   |
| -------------------- | ----------------------------------------- | ------------------------- |
| `GAUGE`              | Cannot meaningfully be summed (temperature, load, ratio) | `METRIC_TYPE_GAUGE` |
| `GAUGE`              | Integer amount that can be summed (bytes in use, process count) | `METRIC_TYPE_UP_DOWN` |
| `GAUGE`              | Fractional amount that can be summed      | `METRIC_TYPE_UP_DOWN_FP`  |
| `DERIVE`, `COUNTER`  | Monotonically increasing integer          | `METRIC_TYPE_COUNTER`     |
| `DERIVE`, `COUNTER`  | Monotonically increasing fraction (seconds) | `METRIC_TYPE_COUNTER_FP` |
| `DERIVE`             | Can decrease (very rare)                  | `METRIC_TYPE_UP_DOWN`     |
| `ABSOLUTE`           | Count since the last read                 | Add it up yourself and report a `METRIC_TYPE_COUNTER` |

To test whether a value can be summed, ask whether the sum across all labels
is meaningful. The sum of memory used, free, and cached is the total memory,
so `system.memory.usage` is an up-down counter. The sum of the load averages
over one, five, and fifteen minutes means nothing, so `system.load` is a
gauge.

Report raw cumulative values and base units. The v5 *disk* plugin reported
the average time per operation in milliseconds. The v6 plugin reports the
total time spent on operations in seconds, and leaves rate calculations to
the consumer:

```c
metric_family_append(
    &fam_ops_time, direction_label, read_direction,
    (value_t){.counter_fp = ((double)read_time_ns) / 1e9}, &m);
```

### Step 3: Map the identifier to labels

| v5 field                         | v6 equivalent                                             |
| -------------------------------- | --------------------------------------------------------- |
| `host`                           | Resource attribute `host.name`, set by `plugin_dispatch_metric_family()` |
| `plugin`                         | Namespace of the metric name; no separate field           |
| `plugin_instance`                | A label, e.g. `system.device`                             |
| `type`                           | Metric family name, unit, and type                        |
| `type_instance`                  | A label, e.g. `system.memory.state`                       |
| Data sources of a multi-value type | A label (e.g. `network.io.direction`), or separate families |
| `values`, `values_len`           | One `metric_t` per value                                  |
| `time`, `interval`               | `metric_t.time`, `metric_t.interval`; filled in automatically when zero |
| `meta`                           | `metric_t.meta`                                           |

Use the label names from the semantic conventions. Define them once as
constants, as the *interface* plugin does:

```c
static char const *const direction_label = "network.io.direction";
static char const *const device_label = "system.device";

static char const *const rx_direction = "receive";
static char const *const tx_direction = "transmit";
```

### Step 4: Build metric families

Declare each metric family with a designated initializer. The strings are
static; you only need to free the metrics you append.

The *load* plugin shows the basic pattern. In v5, it dispatched one value
list with three values:

```c
value_list_t vl = VALUE_LIST_INIT;
value_t values[] = {
    {.gauge = snum},
    {.gauge = mnum},
    {.gauge = lnum},
};

vl.values = values;
vl.values_len = STATIC_ARRAY_SIZE(values);
sstrncpy(vl.plugin, "load", sizeof(vl.plugin));
sstrncpy(vl.type, "load", sizeof(vl.type));

plugin_dispatch_values(&vl);
```

In v6, it dispatches one family with three metrics. The data source names
become values of the `duration` label:

```c
metric_family_t fam = {
    .name = "system.load",
    .help = "System load average over a given duration",
    .type = METRIC_TYPE_GAUGE,
};

metric_family_append(&fam, "duration", "1m", (value_t){.gauge = l1}, NULL);
metric_family_append(&fam, "duration", "5m", (value_t){.gauge = l5}, NULL);
metric_family_append(&fam, "duration", "15m", (value_t){.gauge = l15}, NULL);

plugin_dispatch_metric_family(&fam);
metric_family_metric_reset(&fam);
```

`metric_family_append()` adds one label to the metric it appends. When several
metrics share labels, put the shared labels on a *template* metric and pass it
as the last argument. `metric_family_append()` copies the template's labels,
so you can reuse the template. The *interface* plugin sets the device once
per interface and adds the direction per metric:

```c
metric_t m = {0};
metric_label_set(&m, device_label, device);

for (size_t i = 0; i < STATIC_ARRAY_SIZE(metrics); i++) {
  /* ... */
  metric_family_append(metrics[i].fam, direction_label,
                       metrics[i].direction, v, &m);
}

metric_reset(&m);
```

To append a metric without labels, use `metric_family_metric_append()` with a
compound literal, as the *memory* plugin does for the total:

```c
metric_family_metric_append(&fam_limit, (metric_t){
                                            .value.up_down = total,
                                        });
```

When a plugin reports several families, keep them in an array indexed by an
enum. The *interface* plugin fills all families in one pass and dispatches
them at the end:

```c
metric_family_t fams[] = {
    [FAM_PACKETS] =
        {
            .name = "system.network.packets",
            .unit = "{packet}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_IO] =
        {
            .name = "system.network.io",
            .help = "Bytes transmitted and received by the network interface.",
            .unit = "By",
            .type = METRIC_TYPE_COUNTER,
        },
    /* ... */
};
```

Always set the `value_t` member that matches the family's type. `value_t` is
a union, so writing `.gauge` into a `METRIC_TYPE_UP_DOWN` family stores the
bits of a `double` that consumers then read as an `int64_t`. The compiler
does not warn about this.

### Step 5: Dispatch and free

Call `plugin_dispatch_metric_family()` once per family, then free the metrics
with `metric_family_metric_reset()`:

```c
int status = plugin_dispatch_metric_family(&fam);
if (status != 0) {
  ERROR("cpu plugin: plugin_dispatch_metric_family failed: %s",
        STRERROR(status));
}

metric_family_metric_reset(&fam);
```

- `plugin_dispatch_metric_family()` copies the family. The caller keeps
  ownership and must free the metrics, also when dispatching fails.
- Do not call `metric_family_free()` on a family declared on the stack. It
  frees the family itself and its name, help, and unit strings, which are
  static.
- `metric_family_metric_reset()` frees the metrics, not the resource
  attributes. If you set resource attributes with
  `metric_family_resource_attribute_update()`, also call
  `label_set_reset(&fam.resource)`.
- Dispatching a family without metrics is a no-op, so you don't need to check
  for empty families.
- The daemon sets `time`, `interval`, and the resource attributes for you.
  Set them yourself only when you know better, e.g. for metrics read from a
  remote host.

### Step 6: Handle missing values

v5 plugins often used `NAN` to mark a value that is not available. Use a
sentinel that fits the value's type instead, and skip the metric:

- for `UP_DOWN` values, use a value that cannot occur, such as `-1` for
  amounts that are never negative, and check for it with `< 0`;
- for `COUNTER` values, ignore zero values if appropriate, or track its
  availability in a separate `bool`;
- for floating-point values (`GAUGE`, `UP_DOWN_FP`, and `COUNTER_FP`), `NAN`
  and `isnan()` remain appropriate.

Do not dispatch a placeholder value. A missing metric is more useful to
consumers than a wrong one.

### Step 7: Keep the configuration compatible

Users upgrade with their existing configuration. If you rename an option,
accept the v5 name as an alias. The *memory* plugin renamed `ValuesAbsolute`
to `ReportUsage` and still accepts both:

```c
if (strcasecmp("ReportUsage", child->key) == 0 ||
    strcasecmp("ValuesAbsolute", child->key) == 0)
  cf_util_get_boolean(child, &report_usage);
```

### Step 8: Test the parsing

The mock implementation of `plugin_dispatch_metric_family()` in
`libplugin_mock` returns `ENOTSUP` and records nothing. To test what your
plugin reports, separate the parsing from the I/O and dispatching:

1. Move the code that turns raw input into metrics into a `static` function
   without side effects. Pass in everything it needs, such as the page size
   or an ignorelist, and let it append to a `metric_family_t *`.
2. Keep file access, system calls, and dispatching in the read callback.
3. Create `src/<plugin>_test.c`. Include the plugin's source file and
   `testing.h`, feed the function fixture input, and check names, labels, and
   values with `metric_label_get()`.
4. Register the test in `Makefile.am` next to the plugin:

   ```make
   test_plugin_example_SOURCES = src/example_test.c
   test_plugin_example_LDFLAGS = $(PLUGIN_LDFLAGS)
   test_plugin_example_LDADD = libplugin_mock.la
   check_PROGRAMS += test_plugin_example
   ```

See [`src/buddyinfo_test.c`](../src/buddyinfo_test.c) and
[`src/cpu_test.c`](../src/cpu_test.c) for examples.

### Step 9: Enable the plugin without compatibility mode

`configure` disables plugins that still use the v5 API unless you pass
`--enable-compatibility-mode`. Plugins that use the shim are listed in
`configure.ac` in the `if test "x$enable_compatibility_mode" = "xno"` block,
with the reason `"no (requires v5 compatibility mode)"`. Once the plugin no
longer uses `value_list_t` or `plugin_dispatch_values()`, delete its line from
that block. Otherwise the plugin is still not built by default.

The CI build jobs pass `--enable-compatibility-mode`, and no CI job fails
when a plugin is disabled, so CI won't catch a forgotten line. To check, run
`./configure` without that option and confirm that the summary lists the
plugin as `yes`.

### Step 10: Document the change

- Update the plugin's section in `src/collectd.conf.pod` for any renamed or
  added option.
- Add a `ChangeLog:` line to your commit message and pull request.
- Name the old and new metric names in the PR description, because renamed metrics break existing dashboards and alerts. See [CONTRIBUTING.md](CONTRIBUTING.md) for the format.

## How to migrate a write plugin

Write plugins receive data instead of producing it. The callback signature
changes from a data set and value list to a metric family:

```c
/* v5 */
static int wl_write(const data_set_t *ds, const value_list_t *vl,
                    user_data_t *user_data);

/* v6 */
static int wl_write(metric_family_t const *fam, user_data_t *user_data);
```

Register the callback with `plugin_register_write()` as before.

### Iterate over metrics

A family can contain any number of metrics. Process each of them:

```c
for (size_t i = 0; i < fam->metric.num; i++) {
  metric_t const *m = fam->metric.ptr + i;
  /* ... */
}
```

Read the name, unit, and type from `fam`, or through `m->family`. Read labels
from `m->label` and resource attributes from `fam->resource`.

### Read values by type

Check `fam->type` before reading `m->value`, and read the matching union
member. The `IS_DOUBLE()` and `IS_MONOTONIC()` macros help when you only need
to know whether a value is fractional or a counter. To print a value in the
correct format, use `value_marshal_text()`.

### Identify metrics and compute rates

- To get a unique, printable identity for a metric, use `metric_identity()`.
  It replaces v5 helpers such as `FORMAT_VL()`.
- To get the rate of a counter, call `uc_get_rate()` with the metric. It
  replaces the v5 `uc_get_rate(ds, vl)`.

### Use the format helpers

Before you write your own serialization, check the shared formatters in
`src/utils/`:

- `format_graphite` for the Graphite plaintext protocol;
- `format_json`, including `format_json_metric_family()`;
- `format_influxdb`, `format_kairosdb`, `format_stackdriver`, and
  `format_open_telemetry`.

The *write_log* plugin shows how little code a write plugin needs when it
uses these helpers:

```c
static int wl_write_json(metric_family_t const *fam) {
  strbuf_t buf = STRBUF_CREATE;

  int status = format_json_metric_family(&buf, fam, /* store rates = */ false);
  if (status != 0) {
    ERROR("write_log plugin: format_json_metric_family failed: %d", status);
  } else {
    INFO("%s", buf.ptr);
  }

  STRBUF_DESTROY(buf);
  return 0;
}
```

### Don't keep pointers

The daemon frees the family after your callback returns. If you need the data
later, for example to send it in batches, copy it with
`metric_family_clone()` and free the copy with `metric_family_free()`.

## Common pitfalls

- **Wrong union member.** Setting `.gauge` in an `UP_DOWN` or `COUNTER`
  family produces nonsense values without a compiler warning. Check every
  `value_t` initializer against the family's `.type`.
- **Changing the type but not the values.** When you change a family's type,
  for example from `GAUGE` to `UP_DOWN`, update every place that appends to
  it, on every platform the plugin supports.
- **Leaking metrics.** Call `metric_family_metric_reset()` after every
  dispatch and `metric_reset()` on every template metric, including on error
  paths.
- **Derived values.** Don't compute rates or averages in a read plugin. Report
  the cumulative counter and let the consumer derive what it needs.
- **Non-base units.** Convert kibibytes to bytes, milliseconds to seconds, and
  pages to bytes or blocks before reporting.
- **Unnamespaced labels.** Use the attribute names from the semantic
  conventions, such as `system.device`, rather than `device` or `instance`.

## Checklist

Use this list to plan and review a migration:

- [ ] Every value the v5 plugin reported is accounted for, or deliberately
      dropped and mentioned in the ChangeLog.
- [ ] Each metric family uses a semantic-convention name if one exists, and
      follows the naming rules otherwise.
- [ ] Each family sets `.name`, `.help`, `.unit`, and `.type`.
- [ ] Each family's type reflects what the value means (Step 2).
- [ ] Every `value_t` uses the member that matches the family's type.
- [ ] `plugin_instance` and `type_instance` are mapped to namespaced labels.
- [ ] Values are cumulative where possible and in base units.
- [ ] Missing values are skipped, not dispatched as placeholders.
- [ ] Every dispatch is followed by `metric_family_metric_reset()`, and every
      template metric by `metric_reset()`.
- [ ] v5 configuration options still work, as aliases if they were renamed.
- [ ] Parsing is in a function without side effects, covered by a unit test
      registered in `Makefile.am`.
- [ ] `src/collectd.conf.pod` is updated.
- [ ] The commit message has a `ChangeLog:` line that names renamed metrics.
- [ ] The plugin is removed from the "requires v5 compatibility mode" list in
      `configure.ac` and builds without `--enable-compatibility-mode`.
- [ ] The code follows [AGENTS.md](../AGENTS.md): `static` functions,
      variables defined on first use, designated initializers, and
      `clang-format` formatting.

## Further reading

- [`src/daemon/metric.h`](../src/daemon/metric.h): metric data structures and
  helper functions.
- [`src/daemon/plugin.h`](../src/daemon/plugin.h): registration and dispatch
  functions.
- [OpenTelemetry semantic conventions for system metrics](https://opentelemetry.io/docs/specs/semconv/system/system-metrics/)
- [OpenTelemetry metrics data model](https://opentelemetry.io/docs/specs/otel/metrics/data-model/)
