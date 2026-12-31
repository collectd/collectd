/**
 * collectd - src/utils/json/json_yajl.h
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

#ifndef UTILS_JSON_YAJL_H
#define UTILS_JSON_YAJL_H 1

/* Implementation of the part of the json-c API that collectd uses, based on
 * YAJL. It is used on systems without json-c 0.14 or later. Do not include this
 * file, include "utils/json/json_parser.h" instead.
 *
 * The functions behave like those of json-c:
 * - "null" is represented by a NULL pointer.
 * - Members of an object are kept in the order of the document. If a key occurs
 *   more than once, the last value is used.
 * - Integers that do not fit into 64 bits are limited to the 64-bit range. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Libraries used by other plugins may be linked with json-c. Use different
 * names, so that they don't call these functions. */
#define json_object_array_get_idx json_yajl_array_get_idx
#define json_object_array_length json_yajl_array_length
#define json_object_get_boolean json_yajl_get_boolean
#define json_object_get_double json_yajl_get_double
#define json_object_get_int64 json_yajl_get_int64
#define json_object_get_string json_yajl_get_string
#define json_object_get_string_len json_yajl_get_string_len
#define json_object_get_type json_yajl_get_type
#define json_object_get_uint64 json_yajl_get_uint64
#define json_object_is_type json_yajl_is_type
#define json_object_object_get_ex json_yajl_object_get_ex
#define json_object_put json_yajl_put

typedef enum {
  json_type_null,
  json_type_boolean,
  json_type_double,
  json_type_int,
  json_type_object,
  json_type_array,
  json_type_string,
} json_type;

struct json_object;
typedef struct json_object json_object;

json_type json_object_get_type(json_object const *obj);
int json_object_is_type(json_object const *obj, json_type type);

/* json_object_put frees "obj" and everything it contains. There are no
 * reference counts. */
int json_object_put(json_object *obj);

bool json_object_get_boolean(json_object const *obj);

/* The functions returning numbers return zero if "obj" is not a number.
 * Fractions are cut off when converting to integers. */
double json_object_get_double(json_object const *obj);
int64_t json_object_get_int64(json_object const *obj);
uint64_t json_object_get_uint64(json_object const *obj);

/* json_object_get_string returns the content of a string or the text of a
 * number, and NULL for other types. */
char const *json_object_get_string(json_object *obj);
int json_object_get_string_len(json_object const *obj);

size_t json_object_array_length(json_object const *obj);
json_object *json_object_array_get_idx(json_object const *obj, size_t index);

/* "value" may be NULL. It is set to NULL if there is no such member. */
bool json_object_object_get_ex(json_object const *obj, char const *key,
                               json_object **value);

/* json_yajl_object_get_idx returns false if there is no member "index". */
bool json_yajl_object_get_idx(json_object const *obj, size_t index, char **key,
                              json_object **value);

/* Like the macro of json-c, this declares "key" and "val". */
#define json_object_object_foreach(obj, key, val)                              \
  char *key = NULL;                                                            \
  json_object *val = NULL;                                                     \
  for (size_t key##_index = 0;                                                 \
       json_yajl_object_get_idx((obj), key##_index, &key, &val);               \
       key##_index++)

#endif /* UTILS_JSON_YAJL_H */
