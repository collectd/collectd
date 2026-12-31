/**
 * collectd - src/utils_format_json.c
 * Copyright (C) 2009-2015  Florian octo Forster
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
 *   Manoj Srivastava <srivasta at google.com>
 **/

#include "collectd.h"
#include "daemon/plugin.h"
#include "daemon/utils_cache.h"
#include "utils/common/common.h"
#include "utils/format_json/format_json.h"
#include "utils/json/json_writer.h"

#define CHECK(f)                                                               \
  do {                                                                         \
    int status = (f);                                                          \
    if (status != 0) {                                                         \
      ERROR("format_json: %s failed with status %d", #f, status);              \
      return status;                                                           \
    }                                                                          \
  } while (0)

static int format_json_meta(json_writer_t *w,
                            notification_meta_t *meta) /* {{{ */
{
  if (meta == NULL)
    return 0;

  CHECK(json_writer_string(w, meta->name));
  switch (meta->type) {
  case NM_TYPE_STRING:
    CHECK(json_writer_string(w, meta->nm_value.nm_string));
    break;
  case NM_TYPE_SIGNED_INT: {
    char buffer[64] = "";
    snprintf(buffer, sizeof(buffer), "%" PRIi64, meta->nm_value.nm_signed_int);
    CHECK(json_writer_string(w, buffer));
    break;
  }
  case NM_TYPE_UNSIGNED_INT: {
    char buffer[64] = "";
    snprintf(buffer, sizeof(buffer), "%" PRIu64,
             meta->nm_value.nm_unsigned_int);
    CHECK(json_writer_string(w, buffer));
    break;
  }
  case NM_TYPE_DOUBLE: {
    char buffer[64] = "";
    snprintf(buffer, sizeof(buffer), JSON_GAUGE_FORMAT,
             meta->nm_value.nm_double);
    CHECK(json_writer_string(w, buffer));
    break;
  }
  case NM_TYPE_BOOLEAN:
    CHECK(json_writer_string(w, meta->nm_value.nm_boolean ? "true" : "false"));
    break;
  default:
    ERROR("format_json_meta: unknown meta data type %d (name \"%s\")",
          meta->type, meta->name);
    CHECK(json_writer_null(w));
  }

  return format_json_meta(w, meta->next);
} /* }}} int format_json_meta */

static int format_time(json_writer_t *w, cdtime_t t) /* {{{ */
{
  char buffer[RFC3339NANO_SIZE] = "";

  if (rfc3339nano(buffer, sizeof(buffer), t) != 0)
    return -1;

  CHECK(json_writer_string(w, buffer));
  return 0;
} /* }}} int format_time */

static int format_label_set(json_writer_t *w, label_set_t labels) {
  CHECK(json_writer_object_open(w)); /* BEGIN labels */

  for (size_t i = 0; i < labels.num; i++) {
    label_pair_t *l = labels.ptr + i;
    CHECK(json_writer_string(w, l->name));
    CHECK(json_writer_string(w, l->value));
  }

  CHECK(json_writer_object_close(w)); /* END labels */
  return 0;
}

/* TODO(octo): format_metric should export the interval, too. */
/* TODO(octo): Decide whether format_metric should export meta data. */
static int format_metric(json_writer_t *w, metric_t const *m) {
  CHECK(json_writer_object_open(w)); /* BEGIN metric */

  if (m->label.num != 0) {
    CHECK(json_writer_string(w, "labels"));
    CHECK(format_label_set(w, m->label));
  }

  if (m->time != 0) {
    CHECK(json_writer_string(w, "timestamp_ms"));

    char buffer[64] = "";
    snprintf(buffer, sizeof(buffer), "%" PRIu64, CDTIME_T_TO_MS(m->time));
    CHECK(json_writer_string(w, buffer));
  }

  strbuf_t buf = STRBUF_CREATE;
  int status = value_marshal_text(&buf, m->value, m->family->type);
  if (status != 0) {
    STRBUF_DESTROY(buf);
    return status;
  }
  CHECK(json_writer_string(w, "value"));
  CHECK(json_writer_string(w, buf.ptr));
  STRBUF_DESTROY(buf);

  CHECK(json_writer_object_close(w)); /* END metric */

  return 0;
}

static char const *metric_type_to_string(metric_type_t type) {
  switch (type) {
  case METRIC_TYPE_GAUGE:
    return "GAUGE";
  case METRIC_TYPE_COUNTER:
    return "COUNTER";
  case METRIC_TYPE_COUNTER_FP:
    return "COUNTER_FP";
  case METRIC_TYPE_UP_DOWN:
    return "UP_DOWN_COUNTER";
  case METRIC_TYPE_UP_DOWN_FP:
    return "UP_DOWN_COUNTER_FP";
  case METRIC_TYPE_UNTYPED:
    break;
  }
  return "INVALID";
}

/* json_metric_family that all metrics in ml have the same name and value_type.
 *
 * Example:
     [
       {
         "name": "roshi_select_call_count",
         "help": "How many select calls have been made.",
         "type": "COUNTER",
         "metrics": [
           {
             "value": "1063110"
           }
         ]
       }
     ]
 */
static int json_metric_family(json_writer_t *w, metric_family_t const *fam) {
  CHECK(json_writer_object_open(w)); /* BEGIN metric family */

  CHECK(json_writer_string(w, "name"));
  CHECK(json_writer_string(w, fam->name));

  CHECK(json_writer_string(w, "type"));
  CHECK(json_writer_string(w, metric_type_to_string(fam->type)));

  CHECK(json_writer_string(w, "metrics"));
  CHECK(json_writer_array_open(w));
  for (size_t i = 0; i < fam->metric.num; i++) {
    metric_t *m = fam->metric.ptr + i;
    int status = format_metric(w, m);
    if (status != 0) {
      return status;
    }
  }
  CHECK(json_writer_array_close(w));

  CHECK(json_writer_object_close(w)); /* END metric family */

  return 0;
}

/* TODO(octo): handle store_rates. */
int format_json_metric_family(strbuf_t *buf, metric_family_t const *fam,
                              bool store_rates) {
  if ((buf == NULL) || (fam == NULL))
    return EINVAL;

  json_writer_t *w = json_writer_create();
  if (w == NULL)
    return ENOMEM;

  json_writer_array_open(w);

  int status = json_metric_family(w, fam);
  if (status != 0) {
    json_writer_destroy(w);
    return status;
  }

  json_writer_array_close(w);

  /* copy to output buffer */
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

  /* If the buffer is not empty, append by converting the closing ']' of "buf"
   * to a comma and skip the opening '[' of "out". */
  if (buf->pos != 0) {
    assert(buf->ptr[buf->pos - 1] == ']');
    buf->ptr[buf->pos - 1] = ',';

    assert(out[0] == '[');
    out++;
  }

  status = strbuf_print(buf, out);

  json_writer_destroy(w);
  return status;
} /* }}} format_json_metric_family */

static int format_alert(json_writer_t *w, notification_t const *n) /* {{{ */
{
  CHECK(json_writer_array_open(w));  /* BEGIN array */
  CHECK(json_writer_object_open(w)); /* BEGIN alert */

  /*
   * labels
   */
  CHECK(json_writer_string(w, "labels"));
  CHECK(json_writer_object_open(w)); /* BEGIN labels */

  CHECK(json_writer_string(w, "alertname"));
  strbuf_t buf = STRBUF_CREATE;
  strbuf_print(&buf, "collectd_");
  if (strcmp(n->plugin, n->type) != 0) {
    strbuf_print(&buf, n->plugin);
    strbuf_print(&buf, "_");
  }
  strbuf_print(&buf, n->type);
  CHECK(json_writer_string(w, buf.ptr));
  STRBUF_DESTROY(buf);

  CHECK(json_writer_string(w, "instance"));
  CHECK(json_writer_string(w, n->host));

  /* mangling of plugin instance and type instance into labels is copied from
   * the Prometheus collectd exporter. */
  if (strlen(n->plugin_instance) > 0) {
    CHECK(json_writer_string(w, n->plugin));
    CHECK(json_writer_string(w, n->plugin_instance));
  }
  if (strlen(n->type_instance) > 0) {
    if (strlen(n->plugin_instance) > 0)
      CHECK(json_writer_string(w, "type"));
    else
      CHECK(json_writer_string(w, n->plugin));
    CHECK(json_writer_string(w, n->type_instance));
  }

  CHECK(json_writer_string(w, "severity"));
  CHECK(json_writer_string(w, (n->severity == NOTIF_FAILURE)   ? "FAILURE"
                              : (n->severity == NOTIF_WARNING) ? "WARNING"
                              : (n->severity == NOTIF_OKAY)    ? "OKAY"
                                                               : "UNKNOWN"));

  CHECK(json_writer_string(w, "service"));
  CHECK(json_writer_string(w, "collectd"));

  CHECK(json_writer_object_close(w)); /* END labels */

  /*
   * annotations
   */
  CHECK(json_writer_string(w, "annotations"));
  CHECK(json_writer_object_open(w)); /* BEGIN annotations */

  CHECK(json_writer_string(w, "summary"));
  CHECK(json_writer_string(w, n->message));

  if (format_json_meta(w, n->meta) != 0) {
    return -1;
  }

  CHECK(json_writer_object_close(w)); /* END annotations */

  CHECK(json_writer_string(w, "startsAt"));
  if (format_time(w, n->time) != 0) {
    return -1;
  }

  CHECK(json_writer_object_close(w)); /* END alert */
  CHECK(json_writer_array_close(w));  /* END array */

  return 0;
} /* }}} format_alert */

/*
 * Format (prometheus/alertmanager v1):
 *
 * [{
 *   "labels": {
 *     "alertname": "collectd_cpu",
 *     "instance":  "host.example.com",
 *     "severity":  "FAILURE",
 *     "service":   "collectd",
 *     "cpu":       "0",
 *     "type":      "wait"
 *   },
 *   "annotations": {
 *     "summary": "...",
 *     // meta
 *   },
 *   "startsAt": <rfc3339 time>,
 *   "endsAt": <rfc3339 time>, // not used
 * }]
 */
int format_json_notification(char *buffer, size_t buffer_size, /* {{{ */
                             notification_t const *n) {
  if ((buffer == NULL) || (n == NULL))
    return EINVAL;

  json_writer_t *w = json_writer_create();
  if (w == NULL)
    return ENOMEM;

  int status = format_alert(w, n);
  if (status != 0) {
    json_writer_destroy(w);
    return status;
  }

  /* copy to output buffer */
  char const *out = NULL;
  status = json_writer_get(w, &out);
  if (status == 0)
    sstrncpy(buffer, out, buffer_size);

  json_writer_destroy(w);
  return status;
} /* }}} format_json_notification */

static int format_metric_identity(json_writer_t *w, metric_t const *m) {
  CHECK(json_writer_object_open(w));

  CHECK(json_writer_string(w, "name"));
  CHECK(json_writer_string(w, m->family->name));

  if (m->family->resource.num != 0) {
    CHECK(json_writer_string(w, "resource"));
    CHECK(format_label_set(w, m->family->resource));
  }

  if (m->label.num != 0) {
    CHECK(json_writer_string(w, "labels"));
    CHECK(format_label_set(w, m->label));
  }

  CHECK(json_writer_object_close(w));
  return 0;
}

int format_json_label_set(strbuf_t *buf, label_set_t labels) {
  if (buf == NULL) {
    return EINVAL;
  }

  json_writer_t *w = json_writer_create();
  if (w == NULL) {
    return ENOMEM;
  }

  int status = format_label_set(w, labels);
  if (status != 0) {
    json_writer_destroy(w);
    return status;
  }

  /* copy to output buffer */
  char const *out = NULL;
  status = json_writer_get(w, &out);
  if (status == 0)
    strbuf_printn(buf, out, json_writer_size(w));

  json_writer_destroy(w);
  return status;
}

int format_json_metric_identity(strbuf_t *buf, metric_t const *m) {
  if (buf == NULL || m == NULL) {
    return EINVAL;
  }

  json_writer_t *w = json_writer_create();
  if (w == NULL) {
    return ENOMEM;
  }

  int status = format_metric_identity(w, m);
  if (status != 0) {
    json_writer_destroy(w);
    return status;
  }

  /* copy to output buffer */
  char const *out = NULL;
  status = json_writer_get(w, &out);
  if (status == 0)
    strbuf_printn(buf, out, json_writer_size(w));

  json_writer_destroy(w);
  return status;
}
