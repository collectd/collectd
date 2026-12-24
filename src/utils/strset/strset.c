/**
 * collectd - src/utils/strset/strset.c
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

#include "collectd.h"

#include "utils/common/common.h"
#include "utils/strset/strset.h"

/* The strings in "ptr" are kept sorted (by strcmp) so that lookups can use a
 * binary search. */
struct strset_s {
  char **ptr;
  size_t num;
};

/* strset_search returns the index at which "s" is stored, or the index at
 * which it would have to be inserted to keep the set sorted. "found" is set to
 * true if "s" is in the set. */
static size_t strset_search(strset_t const *set, char const *s, bool *found) {
  size_t lo = 0;
  size_t hi = set->num;

  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    int cmp = strcmp(s, set->ptr[mid]);
    if (cmp == 0) {
      *found = true;
      return mid;
    }

    if (cmp < 0) {
      hi = mid;
    } else {
      lo = mid + 1;
    }
  }

  *found = false;
  return lo;
}

strset_t *strset_create(void) { return calloc(1, sizeof(strset_t)); }

void strset_destroy(strset_t *set) {
  if (set == NULL) {
    return;
  }

  strset_reset(set);
  free(set);
}

void strset_reset(strset_t *set) {
  if (set == NULL) {
    return;
  }

  for (size_t i = 0; i < set->num; i++) {
    sfree(set->ptr[i]);
  }
  sfree(set->ptr);
  set->num = 0;
}

int strset_add(strset_t *set, char const *s) {
  if ((set == NULL) || (s == NULL)) {
    return EINVAL;
  }

  bool found = false;
  size_t idx = strset_search(set, s, &found);
  if (found) {
    return EEXIST;
  }

  char *copy = strdup(s);
  if (copy == NULL) {
    return ENOMEM;
  }

  char **ptr = realloc(set->ptr, sizeof(*set->ptr) * (set->num + 1));
  if (ptr == NULL) {
    free(copy);
    return ENOMEM;
  }
  set->ptr = ptr;

  memmove(set->ptr + idx + 1, set->ptr + idx,
          sizeof(*set->ptr) * (set->num - idx));
  set->ptr[idx] = copy;
  set->num++;

  return 0;
}

int strset_add_array(strset_t *set, char const *const *items,
                     size_t items_num) {
  if (set == NULL || (items == NULL && items_num > 0)) {
    return EINVAL;
  }

  for (size_t i = 0; i < items_num; i++) {
    int status = strset_add(set, items[i]);
    if (status != 0 && status != EEXIST) {
      return status;
    }
  }

  return 0;
}

bool strset_contains(strset_t const *set, char const *s) {
  if ((set == NULL) || (s == NULL)) {
    return false;
  }

  bool found = false;
  strset_search(set, s, &found);
  return found;
}

size_t strset_size(strset_t const *set) {
  if (set == NULL) {
    return 0;
  }

  return set->num;
}

int strset_foreach(strset_t const *set, int (*cb)(char const *, void *),
                   void *user_data) {
  if (cb == NULL) {
    return EINVAL;
  }
  if (set == NULL) {
    return 0;
  }

  for (size_t i = 0; i < set->num; i++) {
    int status = cb(set->ptr[i], user_data);
    if (status == STRSET_STOP) {
      return 0;
    }
    if (status != 0) {
      return status;
    }
  }

  return 0;
}

bool strset_remove(strset_t *set, char const *s) {
  if ((set == NULL) || (s == NULL)) {
    return false;
  }

  bool found = false;
  size_t idx = strset_search(set, s, &found);
  if (!found) {
    return false;
  }

  free(set->ptr[idx]);
  memmove(set->ptr + idx, set->ptr + idx + 1,
          sizeof(*set->ptr) * (set->num - (idx + 1)));
  set->num--;

  if (set->num == 0) {
    sfree(set->ptr);
  }

  return true;
}
