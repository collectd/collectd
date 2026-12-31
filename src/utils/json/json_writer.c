/**
 * collectd - src/utils/json/json_writer.c
 * Copyright (C) 2026       Bernd Zeimetz
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 **/

#include "collectd.h"

#include "utils/json/json_writer.h"

/* The state of an object or array that has not been closed yet. */
typedef enum {
  JSON_ARRAY_FIRST,
  JSON_ARRAY_NEXT,
  JSON_OBJECT_FIRST_KEY,
  JSON_OBJECT_KEY,
  JSON_OBJECT_VALUE,
} json_state_t;

struct json_writer_s {
  char *buffer;
  size_t buffer_size;
  size_t buffer_fill;

  json_state_t stack[JSON_WRITER_MAX_DEPTH];
  size_t depth;

  int status;
};

static int json_fail(json_writer_t *w, int status) {
  if (w->status == 0)
    w->status = status;
  return w->status;
}

/* json_append adds "size" bytes to the buffer and keeps it null-terminated. */
static int json_append(json_writer_t *w, char const *data, size_t size) {
  size_t need = w->buffer_fill + size + 1;
  if (need <= size)
    return json_fail(w, ENOMEM);

  if (need > w->buffer_size) {
    size_t new_size = (w->buffer_size == 0) ? 512 : 2 * w->buffer_size;
    if (new_size < need)
      new_size = need;

    char *new_buffer = realloc(w->buffer, new_size);
    if (new_buffer == NULL)
      return json_fail(w, ENOMEM);

    w->buffer = new_buffer;
    w->buffer_size = new_size;
  }

  memcpy(w->buffer + w->buffer_fill, data, size);
  w->buffer_fill += size;
  w->buffer[w->buffer_fill] = 0;
  return 0;
}

/* json_begin_value checks that a value is allowed at the current position, adds
 * the separator and advances the state. */
static int json_begin_value(json_writer_t *w, bool is_string) {
  if (w->status != 0)
    return w->status;

  if (w->depth == 0) {
    /* only one value is allowed at the top level. */
    return (w->buffer_fill == 0) ? 0 : json_fail(w, EINVAL);
  }

  json_state_t *state = w->stack + (w->depth - 1);
  switch (*state) {
  case JSON_ARRAY_FIRST:
    *state = JSON_ARRAY_NEXT;
    return 0;
  case JSON_ARRAY_NEXT:
    return json_append(w, ",", 1);
  case JSON_OBJECT_FIRST_KEY:
    *state = JSON_OBJECT_VALUE;
    return is_string ? 0 : json_fail(w, EINVAL);
  case JSON_OBJECT_KEY:
    *state = JSON_OBJECT_VALUE;
    return is_string ? json_append(w, ",", 1) : json_fail(w, EINVAL);
  case JSON_OBJECT_VALUE:
    *state = JSON_OBJECT_KEY;
    return json_append(w, ":", 1);
  }

  return json_fail(w, EINVAL);
}

/* json_literal adds a value that does not need to be escaped. */
static int json_literal(json_writer_t *w, char const *s) {
  int status = json_begin_value(w, /* is_string = */ false);
  if (status != 0)
    return status;

  return json_append(w, s, strlen(s));
}

static int json_open(json_writer_t *w, char const *bracket,
                     json_state_t state) {
  int status = json_literal(w, bracket);
  if (status != 0)
    return status;

  if (w->depth >= JSON_WRITER_MAX_DEPTH)
    return json_fail(w, ENOBUFS);

  w->stack[w->depth] = state;
  w->depth++;
  return 0;
}

static int json_close(json_writer_t *w, char const *bracket, json_state_t first,
                      json_state_t next) {
  if (w->status != 0)
    return w->status;

  if (w->depth == 0)
    return json_fail(w, EINVAL);

  json_state_t state = w->stack[w->depth - 1];
  if ((state != first) && (state != next))
    return json_fail(w, EINVAL);

  w->depth--;
  return json_append(w, bracket, 1);
}

json_writer_t *json_writer_create(void) {
  return calloc(1, sizeof(json_writer_t));
}

void json_writer_destroy(json_writer_t *w) {
  if (w == NULL)
    return;

  free(w->buffer);
  free(w);
}

void json_writer_reset(json_writer_t *w) {
  w->buffer_fill = 0;
  w->depth = 0;
  w->status = 0;
}

int json_writer_object_open(json_writer_t *w) {
  return json_open(w, "{", JSON_OBJECT_FIRST_KEY);
}

int json_writer_object_close(json_writer_t *w) {
  return json_close(w, "}", JSON_OBJECT_FIRST_KEY, JSON_OBJECT_KEY);
}

int json_writer_array_open(json_writer_t *w) {
  return json_open(w, "[", JSON_ARRAY_FIRST);
}

int json_writer_array_close(json_writer_t *w) {
  return json_close(w, "]", JSON_ARRAY_FIRST, JSON_ARRAY_NEXT);
}

int json_writer_string(json_writer_t *w, char const *s) {
  if (s == NULL)
    return json_writer_null(w);

  int status = json_begin_value(w, /* is_string = */ true);
  if (status != 0)
    return status;

  json_append(w, "\"", 1);
  while (*s != 0) {
    /* Copy everything up to the next character that must be escaped. */
    size_t len = 0;
    while (((unsigned char)s[len] >= 0x20) && (s[len] != '"') &&
           (s[len] != '\\'))
      len++;
    if (len != 0) {
      json_append(w, s, len);
      s += len;
      continue;
    }

    char escaped[8] = "";
    switch (*s) {
    case '"':
    case '\\':
      snprintf(escaped, sizeof(escaped), "\\%c", *s);
      break;
    case '\b':
      snprintf(escaped, sizeof(escaped), "\\b");
      break;
    case '\f':
      snprintf(escaped, sizeof(escaped), "\\f");
      break;
    case '\n':
      snprintf(escaped, sizeof(escaped), "\\n");
      break;
    case '\r':
      snprintf(escaped, sizeof(escaped), "\\r");
      break;
    case '\t':
      snprintf(escaped, sizeof(escaped), "\\t");
      break;
    default:
      snprintf(escaped, sizeof(escaped), "\\u00%02X", (unsigned char)*s);
    }
    json_append(w, escaped, strlen(escaped));
    s++;
  }
  json_append(w, "\"", 1);

  return w->status;
}

int json_writer_double(json_writer_t *w, double d) {
  if (w->status != 0)
    return w->status;

  if (!isfinite(d))
    return json_fail(w, EDOM);

  char buffer[64];
  snprintf(buffer, sizeof(buffer), "%.20g", d);
  if (strspn(buffer, "0123456789-") == strlen(buffer)) {
    size_t len = strlen(buffer);
    snprintf(buffer + len, sizeof(buffer) - len, ".0");
  }
  return json_literal(w, buffer);
}

int json_writer_int64(json_writer_t *w, int64_t i) {
  char buffer[32];
  snprintf(buffer, sizeof(buffer), "%" PRId64, i);
  return json_literal(w, buffer);
}

int json_writer_uint64(json_writer_t *w, uint64_t u) {
  char buffer[32];
  snprintf(buffer, sizeof(buffer), "%" PRIu64, u);
  return json_literal(w, buffer);
}

int json_writer_bool(json_writer_t *w, bool b) {
  return json_literal(w, b ? "true" : "false");
}

int json_writer_null(json_writer_t *w) { return json_literal(w, "null"); }

size_t json_writer_size(json_writer_t const *w) { return w->buffer_fill; }

int json_writer_get(json_writer_t const *w, char const **json) {
  if (w->status != 0)
    return w->status;
  if ((w->depth != 0) || (w->buffer_fill == 0))
    return EINVAL;

  *json = w->buffer;
  return 0;
}
