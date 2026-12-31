/**
 * collectd - src/utils_format_json.c
 * Copyright (C) 2023       Florian octo Forster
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

#include "utils/format_json/format_json.h"
#include "utils/json/json_writer.h"

static void log_writer_error(int line, const char *fname, int status) {
  if (strncmp(fname, "json_writer_", strlen("json_writer_")) != 0) {
    return;
  }
  ERROR("open_telemetry.c:%d: %s failed with status %d", line, fname, status);
}

#define CHECK(f)                                                               \
  do {                                                                         \
    int status = (f);                                                          \
    if (status != 0) {                                                         \
      log_writer_error(__LINE__, #f, status);                                  \
      return status;                                                           \
    }                                                                          \
  } while (0)

/* json_add_double adds a floating point number. JSON has no representation for
 * NaN and infinity, the Protobuf JSON mapping encodes them as strings. */
static int json_add_double(json_writer_t *w, double d) {
  if (isnan(d)) {
    return json_writer_string(w, "NaN");
  }
  if (isinf(d)) {
    return json_writer_string(w, (d > 0) ? "Infinity" : "-Infinity");
  }

  CHECK(json_writer_double(w, d));
  return 0;
}

static int key_value(json_writer_t *w, label_pair_t label) {
  CHECK(json_writer_object_open(w)); /* BEGIN KeyValue */

  CHECK(json_writer_string(w, "key"));
  CHECK(json_writer_string(w, label.name));

  CHECK(json_writer_string(w, "value"));
  CHECK(json_writer_object_open(w)); /* BEGIN AnyValue */
  CHECK(json_writer_string(w, "stringValue"));
  CHECK(json_writer_string(w, label.value));
  CHECK(json_writer_object_close(w)); /* END AnyValue */

  CHECK(json_writer_object_close(w)); /* END KeyValue */
  return 0;
}

static int number_data_point(json_writer_t *w, metric_t const *m) {
  CHECK(json_writer_object_open(w)); /* BEGIN NumberDataPoint */

  CHECK(json_writer_string(w, "attributes"));
  CHECK(json_writer_array_open(w));
  for (size_t i = 0; i < m->label.num; i++) {
    CHECK(key_value(w, m->label.ptr[i]));
  }
  CHECK(json_writer_array_close(w));

  CHECK(json_writer_string(w, "timeUnixNano"));
  CHECK(json_writer_int64(w, CDTIME_T_TO_NS(m->time)));

  switch (m->family->type) {
  case METRIC_TYPE_GAUGE:
    CHECK(json_writer_string(w, "asDouble"));
    CHECK(json_add_double(w, m->value.gauge));
    break;
  case METRIC_TYPE_COUNTER:
    CHECK(json_writer_string(w, "asInt"));
    CHECK(json_writer_int64(w, (long long int)m->value.counter));
    break;
  case METRIC_TYPE_COUNTER_FP:
    CHECK(json_writer_string(w, "asDouble"));
    CHECK(json_add_double(w, m->value.counter_fp));
    break;
  case METRIC_TYPE_UP_DOWN:
    CHECK(json_writer_string(w, "asInt"));
    CHECK(json_writer_int64(w, (long long int)m->value.up_down));
    break;
  case METRIC_TYPE_UP_DOWN_FP:
    CHECK(json_writer_string(w, "asDouble"));
    CHECK(json_add_double(w, m->value.up_down_fp));
    break;
  case METRIC_TYPE_UNTYPED:
    ERROR("format_json_open_telemetry: Unexpected metric type: %d",
          m->family->type);
    return EINVAL;
  }

  CHECK(json_writer_object_close(w)); /* END NumberDataPoint */
  return 0;
}

static int gauge(json_writer_t *w, metric_family_t const *fam) {
  CHECK(json_writer_object_open(w)); /* BEGIN Gauge */

  CHECK(json_writer_string(w, "dataPoints"));
  CHECK(json_writer_array_open(w));
  for (size_t i = 0; i < fam->metric.num; i++) {
    CHECK(number_data_point(w, fam->metric.ptr + i));
  }
  CHECK(json_writer_array_close(w));

  CHECK(json_writer_object_close(w)); /* END Gauge */
  return 0;
}

static int sum(json_writer_t *w, metric_family_t const *fam) {
  CHECK(json_writer_object_open(w)); /* BEGIN Sum */

  CHECK(json_writer_string(w, "dataPoints"));
  CHECK(json_writer_array_open(w));
  for (size_t i = 0; i < fam->metric.num; i++) {
    CHECK(number_data_point(w, fam->metric.ptr + i));
  }
  CHECK(json_writer_array_close(w));

  /* OTLP requires enum values to be encoded as integers. */
  int const aggregation_temporality_cumulative = 2;
  CHECK(json_writer_string(w, "aggregationTemporality"));
  CHECK(json_writer_int64(w, aggregation_temporality_cumulative));

  CHECK(json_writer_string(w, "isMonotonic"));
  CHECK(json_writer_bool(w, IS_MONOTONIC(fam->type) != 0));

  CHECK(json_writer_object_close(w)); /* END Sum */
  return 0;
}

static int metric(json_writer_t *w, metric_family_t const *fam) {
  CHECK(json_writer_object_open(w)); /* BEGIN Metric */

  CHECK(json_writer_string(w, "name"));
  CHECK(json_writer_string(w, fam->name));

  if (fam->unit != NULL) {
    CHECK(json_writer_string(w, "unit"));
    CHECK(json_writer_string(w, fam->unit));
  }

  if (fam->help != NULL) {
    CHECK(json_writer_string(w, "description"));
    CHECK(json_writer_string(w, fam->help));
  }

  switch (fam->type) {
  case METRIC_TYPE_GAUGE:
    CHECK(json_writer_string(w, "gauge"));
    CHECK(gauge(w, fam));
    break;
  case METRIC_TYPE_COUNTER:
  case METRIC_TYPE_COUNTER_FP:
  case METRIC_TYPE_UP_DOWN:
  case METRIC_TYPE_UP_DOWN_FP:
    CHECK(json_writer_string(w, "sum"));
    CHECK(sum(w, fam));
    break;
  case METRIC_TYPE_UNTYPED:
    ERROR("format_json_open_telemetry: Unexpected metric type: %d", fam->type);
    return EINVAL;
  }

  CHECK(json_writer_object_close(w)); /* END Metric */
  return 0;
}

static int instrumentation_scope(json_writer_t *w) {
  CHECK(json_writer_object_open(w)); /* BEGIN InstrumentationScope */

  CHECK(json_writer_string(w, "name"));
  CHECK(json_writer_string(w, PACKAGE_NAME));

  CHECK(json_writer_string(w, "version"));
  CHECK(json_writer_string(w, PACKAGE_VERSION));

  CHECK(json_writer_object_close(w)); /* END InstrumentationScope */
  return 0;
}

static int scope_metrics(json_writer_t *w, resource_metrics_t const *rm) {
  CHECK(json_writer_object_open(w)); /* BEGIN ScopeMetrics */

  CHECK(json_writer_string(w, "scope"));
  CHECK(instrumentation_scope(w));

  CHECK(json_writer_string(w, "metrics"));
  CHECK(json_writer_array_open(w));
  for (size_t i = 0; i < rm->families_num; i++) {
    CHECK(metric(w, rm->families[i]));
  }
  CHECK(json_writer_array_close(w));

  CHECK(json_writer_object_close(w)); /* END ScopeMetrics */
  return 0;
}

static int resource(json_writer_t *w, label_set_t res) {
  CHECK(json_writer_object_open(w)); /* BEGIN Resource */

  CHECK(json_writer_string(w, "attributes"));
  CHECK(json_writer_array_open(w));
  for (size_t i = 0; i < res.num; i++) {
    CHECK(key_value(w, res.ptr[i]));
  }
  CHECK(json_writer_array_close(w));

  CHECK(json_writer_object_close(w)); /* END Resource */
  return 0;
}

static int add_resource_metric(json_writer_t *w, resource_metrics_t const *rm) {
  CHECK(json_writer_object_open(w)); /* BEGIN ResourceMetrics */

  if (rm->resource.num > 0) {
    CHECK(json_writer_string(w, "resource"));
    CHECK(resource(w, rm->resource));
  }

  CHECK(json_writer_string(w, "scopeMetrics"));
  CHECK(json_writer_array_open(w));
  CHECK(scope_metrics(w, rm));
  CHECK(json_writer_array_close(w));

  CHECK(json_writer_object_close(w)); /* END ResourceMetrics */
  return 0;
}

static int metrics_service_request(json_writer_t *w,
                                   resource_metrics_set_t const *set) {
  CHECK(json_writer_object_open(w)); /* BEGIN ExportMetricsServiceRequest */

  CHECK(json_writer_string(w, "resourceMetrics"));
  CHECK(json_writer_array_open(w));
  for (size_t i = 0; i < set->num; i++) {
    CHECK(add_resource_metric(w, set->ptr + i));
  }
  CHECK(json_writer_array_close(w));

  CHECK(json_writer_object_close(w)); /* END ExportMetricsServiceRequest */
  return 0;
}

int format_json_open_telemetry(strbuf_t *buf,
                               resource_metrics_set_t const *set) {
  if (buf->pos != 0) {
    ERROR("format_json_open_telemetry: buffer is not empty.");
    return EINVAL;
  }

  json_writer_t *w = json_writer_create();
  if (w == NULL) {
    ERROR("format_json_open_telemetry: json_writer_create() failed.");
    return ENOMEM;
  }

  int status = metrics_service_request(w, set);
  if (status != 0) {
    json_writer_destroy(w);
    return status;
  }

  char const *out = NULL;
  status = json_writer_get(w, &out);
  if (status != 0) {
    json_writer_destroy(w);
    return status;
  }

  if (buf->fixed) {
    size_t avail = (buf->size == 0) ? 0 : buf->size - (buf->pos + 1);
    if (avail < json_writer_size(w)) {
      json_writer_destroy(w);
      return ENOBUFS;
    }
  }

  status = strbuf_print(buf, out);
  json_writer_destroy(w);
  return status;
}
