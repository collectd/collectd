/**
 * collectd - src/utils/json/json_writer.h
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

#ifndef UTILS_JSON_WRITER_H
#define UTILS_JSON_WRITER_H 1

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* JSON_WRITER_MAX_DEPTH is the maximum number of nested objects and arrays. */
#define JSON_WRITER_MAX_DEPTH 128

/* json_writer_t creates a compact JSON document in memory.
 *
 * Commas and colons are added automatically. Within an object, keys and values
 * are added alternately; keys are added with json_writer_string().
 *
 * All functions returning an int return zero on success and an errno value
 * otherwise. Errors are sticky: after an error, nothing is added any more and
 * all functions, including json_writer_get(), return the first error. Callers
 * may therefore add a number of elements and check for errors only once, at the
 * end. */
struct json_writer_s;
typedef struct json_writer_s json_writer_t;

/* json_writer_create allocates a new writer, which must be freed using
 * json_writer_destroy. Returns NULL if out of memory. */
json_writer_t *json_writer_create(void);
void json_writer_destroy(json_writer_t *w);

/* json_writer_reset removes the content and clears the error status. */
void json_writer_reset(json_writer_t *w);

int json_writer_object_open(json_writer_t *w);
int json_writer_object_close(json_writer_t *w);
int json_writer_array_open(json_writer_t *w);
int json_writer_array_close(json_writer_t *w);

/* json_writer_string adds a string or an object key. If "s" is NULL, a JSON
 * null is added; NULL is not allowed for keys. "s" should be valid UTF-8; bytes
 * outside of the ASCII range are copied without checking them. */
int json_writer_string(json_writer_t *w, char const *s);

/* json_writer_double adds a number. JSON cannot represent NaN and infinity,
 * EDOM is returned for these. */
int json_writer_double(json_writer_t *w, double d);
int json_writer_int64(json_writer_t *w, int64_t i);
int json_writer_uint64(json_writer_t *w, uint64_t u);
int json_writer_bool(json_writer_t *w, bool b);
int json_writer_null(json_writer_t *w);

/* json_writer_size returns the current size of the document in bytes. */
size_t json_writer_size(json_writer_t const *w);

/* json_writer_get points "json" to the null-terminated document. It is valid
 * until the writer is modified or destroyed. Returns EINVAL if the document is
 * not complete. */
int json_writer_get(json_writer_t const *w, char const **json);

#endif /* UTILS_JSON_WRITER_H */
