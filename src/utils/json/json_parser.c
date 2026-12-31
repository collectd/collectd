/**
 * collectd - src/utils/json/json_parser.c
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

#include <limits.h>

#if HAVE_LIBJSON_C
int json_parser_parse(char const *data, size_t data_len, json_object **ret_root,
                      char *errbuf, size_t errbuf_size) {
  *ret_root = NULL;

  if (data == NULL || data_len > INT_MAX) {
    ssnprintf(errbuf, errbuf_size, "%s",
              (data == NULL) ? "no data" : "document is too large");
    return (data == NULL) ? EINVAL : EFBIG;
  }

  json_tokener *tok = json_tokener_new_ex(JSON_PARSER_MAX_DEPTH);
  if (tok == NULL) {
    ssnprintf(errbuf, errbuf_size, "json_tokener_new_ex failed");
    return ENOMEM;
  }
  /* JSON_TOKENER_STRICT is not used because it makes json-c 0.19 reject
   * documents with integers of more than 64 bits. */
  json_tokener_set_flags(tok, JSON_TOKENER_VALIDATE_UTF8);

  json_object *root = json_tokener_parse_ex(tok, data, (int)data_len);
  enum json_tokener_error err = json_tokener_get_error(tok);
  size_t end = json_tokener_get_parse_end(tok);
  if (err == json_tokener_continue) {
    /* Numbers and literals are only complete when the end is known, which is
     * signaled by a null byte. */
    root = json_tokener_parse_ex(tok, "", 1);
    err = json_tokener_get_error(tok);
    end = data_len;
  }
  json_tokener_free(tok);

  if (err != json_tokener_success) {
    ssnprintf(errbuf, errbuf_size, "%s at offset %" PRIsz,
              json_tokener_error_desc(err), end);
    json_object_put(root);
    return EINVAL;
  }

  for (size_t i = end; i < data_len; i++) {
    if (strchr(" \t\r\n", data[i]) != NULL && data[i] != '\0')
      continue;
    ssnprintf(errbuf, errbuf_size,
              "unexpected data after the document at offset %" PRIsz, i);
    json_object_put(root);
    return EINVAL;
  }

  *ret_root = root;
  return 0;
}
#endif /* HAVE_LIBJSON_C */

json_object *json_parser_find(json_object *root, char const *const *path,
                              json_type type) {
  json_object *obj = root;
  for (; *path != NULL; path++) {
    if (!json_object_is_type(obj, json_type_object) ||
        !json_object_object_get_ex(obj, *path, &obj))
      return NULL;
  }

  return json_object_is_type(obj, type) ? obj : NULL;
}

char const *json_parser_string(json_object *obj) {
  return json_object_is_type(obj, json_type_string)
             ? json_object_get_string(obj)
             : NULL;
}

int json_parser_int64(json_object *obj, int64_t *ret_value) {
  if (!json_object_is_type(obj, json_type_int))
    return EINVAL;

  /* json-c limits integers to the range from INT64_MIN to UINT64_MAX. */
  int64_t value = json_object_get_int64(obj);
  if (value == INT64_MIN ||
      (value == INT64_MAX && json_object_get_uint64(obj) != INT64_MAX))
    return ERANGE;

  *ret_value = value;
  return 0;
}
