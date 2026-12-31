/**
 * collectd - src/utils_format_kairosdb.c
 * Copyright (C) 2016       Aurelien beorn Rougemont
 * Copyright (C) 2020       Florian Forster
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
 *   Aurelien beorn Rougemont <beorn at gandi dot net>
 *   Manoj Srivastava <srivasta at google.com>
 *   Florian Forster <octo at collectd.org>
 **/

#include "collectd.h"

#include "utils/format_kairosdb/format_kairosdb.h"

#include "plugin.h"
#include "utils/common/common.h"
#include "utils/json/json_writer.h"
#include "utils_cache.h"

/* This is the KAIROSDB format for write_http output
 *
 * Target format
 * [
 *   {
 *     "name":"cpu_usage"
 *     "timestamp": 1453897164060,
 *     "value": 97.1,
 *     "ttl": 300,
 *     "tags": {
 *          "instance": "example.com",
 *          "cpu":      "0",
 *          "state":    "idle"
 *     }
 *   }
 * ]
 */
#define CHECK(f)                                                               \
  do {                                                                         \
    int status = (f);                                                          \
    if (status != 0) {                                                         \
      ERROR("format_kairosdb: %s failed with status %d", #f, status);          \
      return status;                                                           \
    }                                                                          \
  } while (0)

static int json_add_rate(json_writer_t *w, metric_t const *m) {
  gauge_t rate = NAN;
  int err = uc_get_rate(m, &rate);
  if (err) {
    ERROR("format_kairosdb: uc_get_rate failed: %s", STRERROR(err));
    return err;
  }

  if (isfinite(rate)) {
    CHECK(json_writer_double(w, rate));
  } else {
    CHECK(json_writer_null(w));
  }

  return 0;
}

static int json_add_value(json_writer_t *w, metric_t const *m,
                          format_kairosdb_opts_t const *opts) {
  if (opts != NULL && opts->store_rates) {
    return json_add_rate(w, m);
  }

  switch (m->family->type) {
  case METRIC_TYPE_GAUGE: {
    double v = m->value.gauge;
    if (isfinite(v)) {
      CHECK(json_writer_double(w, v));
    } else {
      CHECK(json_writer_null(w));
    }
    return 0;
  }
  case METRIC_TYPE_COUNTER:
    CHECK(json_writer_int64(w, (int64_t)m->value.counter));
    return 0;
  case METRIC_TYPE_COUNTER_FP:
    CHECK(json_writer_double(w, m->value.counter_fp));
    return 0;
  case METRIC_TYPE_UP_DOWN:
    CHECK(json_writer_int64(w, (int64_t)m->value.up_down));
    return 0;
  case METRIC_TYPE_UP_DOWN_FP:
    CHECK(json_writer_double(w, m->value.up_down_fp));
    return 0;
  case METRIC_TYPE_UNTYPED:
    break;
  }

  ERROR("format_kairosdb: Invalid metric type: %d", m->family->type);
  return EINVAL;
}

static int json_add_metric(json_writer_t *w, metric_t const *m,
                           format_kairosdb_opts_t const *opts) {
  CHECK(json_writer_object_open(w));

  CHECK(json_writer_string(w, "name"));
  if ((opts != NULL) && (opts->metrics_prefix != NULL)) {
    strbuf_t buf = STRBUF_CREATE;
    strbuf_print(&buf, opts->metrics_prefix);
    strbuf_print(&buf, m->family->name);
    CHECK(json_writer_string(w, buf.ptr));
    STRBUF_DESTROY(buf);
  } else {
    CHECK(json_writer_string(w, m->family->name));
  }

  CHECK(json_writer_string(w, "timestamp"));
  CHECK(json_writer_int64(w, (int64_t)CDTIME_T_TO_MS(m->time)));

  CHECK(json_writer_string(w, "value"));
  CHECK(json_add_value(w, m, opts));

  if ((opts != NULL) && (opts->ttl_secs != 0)) {
    CHECK(json_writer_string(w, "ttl"));
    CHECK(json_writer_int64(w, (int64_t)opts->ttl_secs));
  }

  if (m->label.num != 0) {
    CHECK(json_writer_string(w, "tags"));
    CHECK(json_writer_object_open(w));

    for (size_t i = 0; i < m->label.num; i++) {
      label_pair_t *l = m->label.ptr + i;
      CHECK(json_writer_string(w, l->name));
      CHECK(json_writer_string(w, l->value));
    }

    CHECK(json_writer_object_close(w));
  }

  CHECK(json_writer_object_close(w));
  return 0;
}

static int json_metric_family(json_writer_t *w, metric_family_t const *fam,
                              format_kairosdb_opts_t const *opts) {
  CHECK(json_writer_array_open(w));

  for (size_t i = 0; i < fam->metric.num; i++) {
    metric_t const *m = fam->metric.ptr + i;
    CHECK(json_add_metric(w, m, opts));
  }

  CHECK(json_writer_array_close(w));
  return 0;
}

int format_kairosdb_metric_family(strbuf_t *buf, metric_family_t const *fam,
                                  format_kairosdb_opts_t const *opts) {
  if ((buf == NULL) || (fam == NULL))
    return EINVAL;

  json_writer_t *w = json_writer_create();
  if (w == NULL)
    return ENOMEM;

  int status = json_metric_family(w, fam, opts);
  if (status != 0) {
    json_writer_destroy(w);
    return status;
  }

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
} /* }}} format_kairosdb_metric_family */
