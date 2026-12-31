/**
 * collectd - src/utils/json/json_yajl.c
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

#include "utils/common/common.h"
#include "utils/json/json_parser.h"

#if !HAVE_LIBJSON_C

#include <limits.h>
#include <yajl/yajl_parse.h>
#if HAVE_YAJL_YAJL_VERSION_H
#include <yajl/yajl_version.h>
#endif

#if defined(YAJL_MAJOR) && (YAJL_MAJOR > 1)
#define HAVE_YAJL_V2 1
typedef size_t yajl_len_t;
#else
typedef unsigned int yajl_len_t;
#endif

struct json_object {
  json_type type;

  bool boolean;
  double number;
  int64_t int64;
  uint64_t uint64;

  /* strings, and the text of numbers */
  char *string;
  size_t string_len;

  /* arrays and objects; keys is NULL for arrays */
  char **keys;
  json_object **values;
  size_t length;
  size_t size;
};

typedef struct {
  json_object *root;
  json_object *stack[JSON_PARSER_MAX_DEPTH];
  size_t depth;

  /* why a callback has canceled the parser */
  int status;
  char const *error;
} parser_t;

int json_object_put(json_object *obj) {
  if (obj == NULL)
    return 0;

  for (size_t i = 0; i < obj->length; i++) {
    if (obj->keys != NULL)
      free(obj->keys[i]);
    json_object_put(obj->values[i]);
  }
  free(obj->keys);
  free(obj->values);
  free(obj->string);
  free(obj);
  return 1;
}

/* parser_abort cancels the parser. */
static int parser_abort(parser_t *p, int status, char const *error) {
  p->status = status;
  p->error = error;
  return 0;
}

/* parser_grow makes room for another element or member. */
static int parser_grow(json_object *obj) {
  if (obj->length < obj->size)
    return 0;

  size_t size = (obj->size == 0) ? 8 : 2 * obj->size;

  json_object **values = realloc(obj->values, size * sizeof(*values));
  if (values == NULL)
    return ENOMEM;
  obj->values = values;

  if (obj->type == json_type_object) {
    char **keys = realloc(obj->keys, size * sizeof(*keys));
    if (keys == NULL)
      return ENOMEM;
    obj->keys = keys;
  }

  obj->size = size;
  return 0;
}

/* parser_add adds a value to the current array or object. It takes ownership of
 * "obj". */
static int parser_add(parser_t *p, json_object *obj) {
  if (p->depth == 0) {
    p->root = obj;
    return 1;
  }

  json_object *parent = p->stack[p->depth - 1];
  if (parent->type == json_type_object) {
    /* The member has been added by on_key. */
    parent->values[parent->length - 1] = obj;
    return 1;
  }

  if (parser_grow(parent) != 0) {
    json_object_put(obj);
    return parser_abort(p, ENOMEM, "out of memory");
  }
  parent->values[parent->length] = obj;
  parent->length++;
  return 1;
}

/* parser_new adds a new value, whose text is a copy of "string". Returns NULL
 * and cancels the parser if out of memory. */
static json_object *parser_new(parser_t *p, json_type type, void const *string,
                               size_t string_len) {
  json_object *obj = calloc(1, sizeof(*obj));
  if (obj == NULL) {
    parser_abort(p, ENOMEM, "out of memory");
    return NULL;
  }
  obj->type = type;

  if (string != NULL) {
    obj->string = malloc(string_len + 1);
    if (obj->string == NULL) {
      sfree(obj);
      parser_abort(p, ENOMEM, "out of memory");
      return NULL;
    }
    memcpy(obj->string, string, string_len);
    obj->string[string_len] = 0;
    obj->string_len = string_len;
  }

  return parser_add(p, obj) ? obj : NULL;
}

static int on_null(void *ctx) { return parser_add(ctx, NULL); }

static int on_boolean(void *ctx, int value) {
  json_object *obj = parser_new(ctx, json_type_boolean, NULL, 0);
  if (obj == NULL)
    return 0;
  obj->boolean = (value != 0);
  return 1;
}

static int on_string(void *ctx, unsigned char const *value, yajl_len_t len) {
  return parser_new(ctx, json_type_string, value, len) != NULL;
}

static int on_number(void *ctx, char const *value, yajl_len_t len) {
  bool is_int = true;
  for (size_t i = 0; i < len; i++) {
    if (strchr(".eE", value[i]) != NULL)
      is_int = false;
  }

  json_object *obj =
      parser_new(ctx, is_int ? json_type_int : json_type_double, value, len);
  if (obj == NULL)
    return 0;

  if (!is_int) {
    double d = strtod(obj->string, NULL);
    obj->number = d;
    /* Fractions are cut off, and values out of range are limited to it. */
    obj->int64 = (d >= 0x1p63)    ? INT64_MAX
                 : (d <= -0x1p63) ? INT64_MIN
                                  : (int64_t)d;
    obj->uint64 = (d >= 0x1p64) ? UINT64_MAX : (d <= 0) ? 0 : (uint64_t)d;
    return 1;
  }

  /* These functions limit the value to the range of the type. */
  char text[32];
  if (value[0] == '-') {
    obj->int64 = (int64_t)strtoll(obj->string, NULL, 10);
    obj->number = (double)obj->int64;
    ssnprintf(text, sizeof(text), "%" PRIi64, obj->int64);
  } else {
    obj->uint64 = (uint64_t)strtoull(obj->string, NULL, 10);
    obj->int64 = (obj->uint64 > INT64_MAX) ? INT64_MAX : (int64_t)obj->uint64;
    obj->number = (double)obj->uint64;
    ssnprintf(text, sizeof(text), "%" PRIu64, obj->uint64);
  }

  /* The text differs if the value is out of range, and for "-0". */
  if (strcmp(text, obj->string) != 0) {
    sstrncpy(obj->string, text, obj->string_len + 1);
    obj->string_len = strlen(obj->string);
  }
  return 1;
}

static int parser_open(parser_t *p, json_type type) {
  if (p->depth >= STATIC_ARRAY_SIZE(p->stack))
    return parser_abort(p, EINVAL, "nesting too deep");

  json_object *obj = parser_new(p, type, NULL, 0);
  if (obj == NULL)
    return 0;

  p->stack[p->depth] = obj;
  p->depth++;
  return 1;
}

static int on_array_open(void *ctx) {
  return parser_open(ctx, json_type_array);
}

static int on_object_open(void *ctx) {
  return parser_open(ctx, json_type_object);
}

static int on_key(void *ctx, unsigned char const *key, yajl_len_t len) {
  parser_t *p = ctx;
  json_object *obj = p->stack[p->depth - 1];

  char *copy = NULL;
  if (parser_grow(obj) == 0)
    copy = strndup((char const *)key, len);
  if (copy == NULL)
    return parser_abort(p, ENOMEM, "out of memory");

  obj->keys[obj->length] = copy;
  obj->values[obj->length] = NULL;
  obj->length++;
  return 1;
}

static int on_array_close(void *ctx) {
  parser_t *p = ctx;
  p->depth--;
  return 1;
}

/* key_compare sorts by key first and by position second. */
static int key_compare(void const *a, void const *b) {
  char **key_a = *(char ***)a;
  char **key_b = *(char ***)b;

  int status = strcmp(*key_a, *key_b);
  if (status != 0)
    return status;
  return (key_a < key_b) ? -1 : (key_a > key_b) ? 1 : 0;
}

/* remove_duplicates keeps the last value of every key, at the position of the
 * first one. */
static int remove_duplicates(json_object *obj) {
  char ***sorted = malloc(obj->length * sizeof(*sorted));
  if (sorted == NULL)
    return ENOMEM;
  for (size_t i = 0; i < obj->length; i++)
    sorted[i] = obj->keys + i;
  qsort(sorted, obj->length, sizeof(*sorted), key_compare);

  size_t first = 0;
  for (size_t i = 1; i < obj->length; i++) {
    if (strcmp(*sorted[first], *sorted[i]) != 0) {
      first = i;
      continue;
    }

    json_object **old_value = obj->values + (sorted[first] - obj->keys);
    json_object **new_value = obj->values + (sorted[i] - obj->keys);
    json_object_put(*old_value);
    *old_value = *new_value;
    sfree(*sorted[i]);
  }
  free(sorted);

  size_t length = 0;
  for (size_t i = 0; i < obj->length; i++) {
    if (obj->keys[i] == NULL)
      continue;
    obj->keys[length] = obj->keys[i];
    obj->values[length] = obj->values[i];
    length++;
  }
  obj->length = length;
  return 0;
}

static int on_object_close(void *ctx) {
  parser_t *p = ctx;
  p->depth--;

  json_object *obj = p->stack[p->depth];
  if (obj->length > 1 && remove_duplicates(obj) != 0)
    return parser_abort(p, ENOMEM, "out of memory");
  return 1;
}

int json_parser_parse(char const *data, size_t data_len, json_object **ret_root,
                      char *errbuf, size_t errbuf_size) {
  *ret_root = NULL;

  if (data == NULL || data_len > INT_MAX) {
    ssnprintf(errbuf, errbuf_size, "%s",
              (data == NULL) ? "no data" : "document is too large");
    return (data == NULL) ? EINVAL : EFBIG;
  }

  yajl_callbacks callbacks = {
      .yajl_null = on_null,
      .yajl_boolean = on_boolean,
      .yajl_number = on_number,
      .yajl_string = on_string,
      .yajl_start_map = on_object_open,
      .yajl_map_key = on_key,
      .yajl_end_map = on_object_close,
      .yajl_start_array = on_array_open,
      .yajl_end_array = on_array_close,
  };
  parser_t p = {0};

#if HAVE_YAJL_V2
  yajl_handle handle = yajl_alloc(&callbacks, /* alloc = */ NULL, &p);
#else
  yajl_parser_config config = {.allowComments = 0, .checkUTF8 = 1};
  yajl_handle handle = yajl_alloc(&callbacks, &config, /* alloc = */ NULL, &p);
#endif
  if (handle == NULL) {
    ssnprintf(errbuf, errbuf_size, "yajl_alloc failed");
    return ENOMEM;
  }

  yajl_status status =
      yajl_parse(handle, (unsigned char const *)data, (yajl_len_t)data_len);
  size_t end = yajl_get_bytes_consumed(handle);
#if HAVE_YAJL_V2
  if (status == yajl_status_ok)
    status = yajl_complete_parse(handle);
#else
  if (status == yajl_status_ok || status == yajl_status_insufficient_data)
    status = yajl_parse_complete(handle);
#endif

  int ret = 0;
  if (p.status != 0) {
    ret = p.status;
    ssnprintf(errbuf, errbuf_size, "%s at offset %" PRIsz, p.error, end);
  } else if (status != yajl_status_ok) {
    ret = EINVAL;
    unsigned char *msg = yajl_get_error(handle, /* verbose = */ 0, NULL, 0);
    /* The message ends with a line break. */
    int msg_len = (msg != NULL) ? (int)strcspn((char *)msg, "\n") : 0;
    ssnprintf(errbuf, errbuf_size, "%.*s at offset %" PRIsz, msg_len,
              (msg != NULL) ? (char *)msg : "", end);
    yajl_free_error(handle, msg);
  }
  yajl_free(handle);

  for (size_t i = end; ret == 0 && i < data_len; i++) {
    if (strchr(" \t\r\n", data[i]) != NULL && data[i] != '\0')
      continue;
    ret = EINVAL;
    ssnprintf(errbuf, errbuf_size,
              "unexpected data after the document at offset %" PRIsz, i);
  }

  if (ret != 0) {
    json_object_put(p.root);
    return ret;
  }

  *ret_root = p.root;
  return 0;
}

json_type json_object_get_type(json_object const *obj) {
  return (obj != NULL) ? obj->type : json_type_null;
}

int json_object_is_type(json_object const *obj, json_type type) {
  return json_object_get_type(obj) == type;
}

bool json_object_get_boolean(json_object const *obj) {
  return json_object_is_type(obj, json_type_boolean) && obj->boolean;
}

double json_object_get_double(json_object const *obj) {
  return (obj != NULL) ? obj->number : 0.0;
}

int64_t json_object_get_int64(json_object const *obj) {
  return (obj != NULL) ? obj->int64 : 0;
}

uint64_t json_object_get_uint64(json_object const *obj) {
  return (obj != NULL) ? obj->uint64 : 0;
}

char const *json_object_get_string(json_object *obj) {
  return (obj != NULL) ? obj->string : NULL;
}

int json_object_get_string_len(json_object const *obj) {
  return json_object_is_type(obj, json_type_string) ? (int)obj->string_len : 0;
}

size_t json_object_array_length(json_object const *obj) {
  return json_object_is_type(obj, json_type_array) ? obj->length : 0;
}

json_object *json_object_array_get_idx(json_object const *obj, size_t index) {
  return (index < json_object_array_length(obj)) ? obj->values[index] : NULL;
}

bool json_yajl_object_get_idx(json_object const *obj, size_t index, char **key,
                              json_object **value) {
  if (!json_object_is_type(obj, json_type_object) || index >= obj->length)
    return false;

  *key = obj->keys[index];
  *value = obj->values[index];
  return true;
}

bool json_object_object_get_ex(json_object const *obj, char const *key,
                               json_object **value) {
  char *member = NULL;
  json_object *member_value = NULL;
  bool found = false;
  for (size_t i = 0;
       !found && json_yajl_object_get_idx(obj, i, &member, &member_value); i++)
    found = (strcmp(member, key) == 0);

  if (value != NULL)
    *value = found ? member_value : NULL;
  return found;
}

#endif /* !HAVE_LIBJSON_C */
