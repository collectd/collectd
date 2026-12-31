/**
 * collectd - src/utils/json/json_parser.h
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

#ifndef UTILS_JSON_PARSER_H
#define UTILS_JSON_PARSER_H 1

/* Either json-c or YAJL is used. In the latter case, only the functions
 * declared in json_yajl.h are available. */
#if HAVE_LIBJSON_C
#include <json-c/json.h>
#else
#include "utils/json/json_yajl.h"
#endif

#include <stddef.h>
#include <stdint.h>

/* JSON_PARSER_MAX_DEPTH limits the number of nested objects and arrays. */
#define JSON_PARSER_MAX_DEPTH 128

/* json_parser_parse parses a complete JSON document.
 *
 * Stores the root of the document in "ret_root" and returns zero on success.
 * The caller must free the root with json_object_put(). The root is NULL if the
 * document is "null": json-c represents all JSON nulls by a NULL pointer.
 *
 * Returns an errno value and stores a message in "errbuf" if there is no valid
 * document, if it is followed by anything but white space, or if it is nested
 * too deeply. If an object has several members with the same name, the last one
 * is used. */
int json_parser_parse(char const *data, size_t data_len, json_object **ret_root,
                      char *errbuf, size_t errbuf_size);

/* json_parser_find returns the value at a path of object members, which is
 * terminated by NULL. Returns NULL if there is no such value or if it does not
 * have the given type. The reference is borrowed from "root". */
json_object *json_parser_find(json_object *root, char const *const *path,
                              json_type type);

/* json_parser_string returns the content of a JSON string, or NULL if "obj" is
 * not a string. json_object_get_string() formats other types as JSON. */
char const *json_parser_string(json_object *obj);

/* json_parser_int64 stores the value of a JSON integer in "ret_value".
 * Returns EINVAL if "obj" is not an integer, and ERANGE if it does not fit into
 * 64 bits. This includes INT64_MIN, which json-c also uses for all integers
 * that are too small. */
int json_parser_int64(json_object *obj, int64_t *ret_value);

#endif /* UTILS_JSON_PARSER_H */
