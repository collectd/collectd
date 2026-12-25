/**
 * collectd - src/utils/strset/strset.h
 * Copyright (C) 2026       Florian octo Forster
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
 *
 * Authors:
 *   Florian octo Forster <octo at collectd.org>
 */

#ifndef UTILS_STRSET_H
#define UTILS_STRSET_H 1

#include <limits.h> /* INT_MIN */
#include <stdbool.h>
#include <stddef.h>

struct strset_s;
typedef struct strset_s strset_t;

/* strset_create allocates a new strset_t on the heap, which must be freed
 * using strset_destroy. */
strset_t *strset_create(void);

/* strset_destroy frees a strset_t* allocated on the heap. */
void strset_destroy(strset_t *buf);

/* strset_reset empties the set. */
void strset_reset(strset_t *buf);

/* strset_add adds a copy of the string "s" to the set. Returns zero if "s" was
 * added, EEXIST if "s" is already in the set, ENOMEM if allocating memory
 * failed, and EINVAL if "set" or "s" is NULL. */
int strset_add(strset_t *set, char const *s);

/* strset_add_array adds the strings in "items" to the set. If one or more
 * entries are already present in the set, they are ignored (not treated as an
 * error). Returns zero on success, ENOMEM if memory allocation failed, or
 * EINVAL if "set" or "items" is NULL. */
int strset_add_array(strset_t *set, char const *const *items, size_t items_num);

/* strset_contains returns true if the string "s" is in the set and false
 * otherwise. */
bool strset_contains(strset_t const *set, char const *s);

/* strset_size returns the number of strings in the set. */
size_t strset_size(strset_t const *set);

/* STRSET_STOP can be returned by a strset_foreach callback to stop the
 * iteration early without signaling an error. INT_MIN does not collide with
 * errno values, -errno values, or -1. */
#define STRSET_STOP INT_MIN

/* strset_foreach calls "cb" for each string in the set, in sorted order. The
 * callback controls the iteration with its return value:
 *
 *   0:           continue with the next string.
 *   STRSET_STOP: stop iterating; strset_foreach returns zero.
 *   other:       stop iterating; strset_foreach returns this value.
 *
 * Returns zero if all strings were visited or the callback returned
 * STRSET_STOP. */
int strset_foreach(strset_t const *set, int (*cb)(char const *, void *),
                   void *user_data);

/* strset_remove removes the string "s" from the set. Returns true if "s" was
 * removed from the set and false otherwise, for example if the string is not
 * in the set. */
bool strset_remove(strset_t *set, char const *s);

#endif
