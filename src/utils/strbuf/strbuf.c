/**
 * collectd - src/utils_strbuf.h
 * Copyright (C) 2017       Florian octo Forster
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

#include "utils/strbuf/strbuf.h"

#include <stdarg.h>

static size_t strbuf_avail(strbuf_t *buf) {
  if ((buf == NULL) || (buf->size == 0)) {
    return 0;
  }

  assert(buf->pos < buf->size);
  return buf->size - (buf->pos + 1);
}

static size_t strbuf_pagesize(void) {
  static size_t cached_pagesize;

  if (!cached_pagesize) {
    long tmp = sysconf(_SC_PAGESIZE);
    if (tmp >= 1)
      cached_pagesize = (size_t)tmp;
    else
      cached_pagesize = 1024;
  }

  return cached_pagesize;
}

/* strbuf_resize resizes an dynamic buffer to ensure that "need" bytes can be
 * stored in it. When called with an empty buffer, i.e. buf->size == 0, it will
 * allocate just enough memory to store need+1 bytes. Subsequent calls will
 * only allocate memory when needed, doubling the allocated memory size each
 * time until the page size is reached, then allocating. */
static int strbuf_resize(strbuf_t *buf, size_t need) {
  if (buf->fixed)
    return 0;

  if (strbuf_avail(buf) > need)
    return 0;

  size_t new_size;
  if (buf->size == 0) {
    /* New buffers: try to use a reasonable default. */
    new_size = 512;
  } else if (buf->size < strbuf_pagesize()) {
    /* Small buffers: double the size. */
    new_size = 2 * buf->size;
  } else {
    /* Large buffers: allocate an additional page. */
    size_t pages = (buf->size + strbuf_pagesize() - 1) / strbuf_pagesize();
    new_size = (pages + 1) * strbuf_pagesize();
  }

  /* Check that the new size is large enough. If not, calculate the exact number
   * of bytes needed. */
  if (new_size < (buf->pos + need + 1))
    new_size = buf->pos + need + 1;

  char *new_ptr = realloc(buf->ptr, new_size);
  if (new_ptr == NULL)
    return ENOMEM;

  buf->ptr = new_ptr;
  buf->size = new_size;

  return 0;
}

strbuf_t *strbuf_create(void) { return calloc(1, sizeof(strbuf_t)); }

strbuf_t *strbuf_create_fixed(void *buffer, size_t buffer_size) {
  strbuf_t *buf = calloc(1, sizeof(*buf));
  if (buf == NULL)
    return NULL;

  *buf = (strbuf_t){
      .ptr = buffer,
      .size = buffer_size,
      .fixed = 1,
  };
  return buf;
}

void strbuf_destroy(strbuf_t *buf) {
  if (buf == NULL) {
    return;
  }

  if (!buf->fixed) {
    free(buf->ptr);
  }
  free(buf);
}

void strbuf_reset(strbuf_t *buf) {
  if (buf == NULL) {
    return;
  }

  buf->pos = 0;
  if (buf->ptr != NULL)
    buf->ptr[buf->pos] = 0;

  if (buf->fixed) {
    return;
  }

  /* Truncate the buffer to the page size. This is deemed a good compromise
   * between freeing memory (after a large buffer has been constructed) and
   * performance (avoid unnecessary allocations). */
  size_t new_size = strbuf_pagesize();
  if (buf->size > new_size) {
    char *new_ptr = realloc(buf->ptr, new_size);
    if (new_ptr != NULL) {
      buf->ptr = new_ptr;
      buf->size = new_size;
    }
  }
}

int strbuf_print(strbuf_t *buf, char const *s) {
  if ((buf == NULL) || (s == NULL))
    return EINVAL;

  size_t s_len = strlen(s);
  int status = strbuf_resize(buf, s_len);
  if (status != 0)
    return status;

  size_t avail = strbuf_avail(buf);
  if (avail == 0)
    return ENOSPC;

  size_t n = (avail < s_len) ? avail : s_len;

  memmove(buf->ptr + buf->pos, s, n);
  buf->pos += n;
  buf->ptr[buf->pos] = 0;

  return (avail < s_len) ? ENOSPC : 0;
}

int strbuf_printf(strbuf_t *buf, char const *format, ...) {
  va_list ap;

  va_start(ap, format);
  int status = vsnprintf(NULL, 0, format, ap);
  va_end(ap);
  if (status <= 0)
    return status;

  size_t s_len = (size_t)status;

  status = strbuf_resize(buf, s_len);
  if (status != 0)
    return status;

  size_t avail = strbuf_avail(buf);
  if (avail == 0)
    return ENOSPC;

  size_t n = (avail < s_len) ? avail : s_len;

  va_start(ap, format);
  (void)vsnprintf(buf->ptr + buf->pos, n + 1, format, ap);
  va_end(ap);

  buf->pos += n;
  buf->ptr[buf->pos] = 0;

  return (avail < s_len) ? ENOSPC : 0;
}

#if !HAVE_STRNLEN
static size_t strnlen(const char *s, size_t maxlen) {
  for (size_t i = 0; i < maxlen; i++) {
    if (s[i] == 0) {
      return i;
    }
  }
  return maxlen;
}
#endif

int strbuf_printn(strbuf_t *buf, char const *s, size_t n) {
  if ((buf == NULL) || (s == NULL))
    return EINVAL;
  if (n == 0) {
    return 0;
  }

  size_t s_len = strnlen(s, n);
  int status = strbuf_resize(buf, s_len);
  if (status != 0)
    return status;

  size_t avail = strbuf_avail(buf);
  if (avail == 0)
    return ENOSPC;

  n = (avail < s_len) ? avail : s_len;

  memmove(buf->ptr + buf->pos, s, n);
  buf->pos += n;
  buf->ptr[buf->pos] = 0;

  return (avail < s_len) ? ENOSPC : 0;
}

int strbuf_print_escaped(strbuf_t *buf, char const *s, char const *need_escape,
                         char escape_char) {
  if ((buf == NULL) || (s == NULL) || (need_escape == NULL) ||
      (escape_char == 0)) {
    return EINVAL;
  }

  size_t s_len = strlen(s);
  while (s_len > 0) {
    size_t valid_len = strcspn(s, need_escape);
    if (valid_len == s_len) {
      return strbuf_print(buf, s);
    }
    if (valid_len != 0) {
      int status = strbuf_printn(buf, s, valid_len);
      if (status != 0) {
        return status;
      }

      s += valid_len;
      s_len -= valid_len;
      continue;
    }

    /* Ensure the escape sequence is not truncated. */
    if (buf->fixed && (strbuf_avail(buf) < 2)) {
      return ENOSPC;
    }

    char c = s[0];
    if (escape_char == '\\') {
      if (c == '\n') {
        c = 'n';
      } else if (c == '\r') {
        c = 'r';
      } else if (c == '\t') {
        c = 't';
      }
    }

    char tmp[3] = {escape_char, c, 0};
    int status = strbuf_print(buf, tmp);
    if (status != 0) {
      return status;
    }

    s++;
    s_len--;
  }

  return 0;
}

static void bitmap_set(uint64_t b[static 4], uint8_t v) {
  uint8_t index = v / 64;
  uint8_t bit = v % 64;
  b[index] |= UINT64_C(1) << bit;
}

static void bitmap_unset(uint64_t b[static 4], uint8_t v) {
  uint8_t index = v / 64;
  uint8_t bit = v % 64;
  b[index] &= ~(UINT64_C(1) << bit);
}

static bool bitmap_lookup(uint64_t b[static 4], uint8_t v) {
  uint8_t index = v / 64;
  uint8_t bit = v % 64;
  return (b[index] & (UINT64_C(1) << bit)) != 0;
}

/* strbuf_print_with_bitmap is a helper function for strbuf_print_restricted and
 * strbuf_print_sanitized. It prints a copy of "s" to "buf", replacing each
 * character that is not set in "bitmap" with "replace_char". */
static int strbuf_print_with_bitmap(strbuf_t *buf, char const *s,
                                    uint64_t bitmap[static 4],
                                    char replace_char) {
  if (buf == NULL || s == NULL || replace_char == 0) {
    return EINVAL;
  }

  size_t start_pos = buf->pos;

  /* On ENOSPC, the truncated copy must still be restricted. */
  int status = strbuf_print(buf, s);
  if ((status != 0) && (status != ENOSPC)) {
    return status;
  }

  for (size_t i = start_pos; i < buf->pos; i++) {
    if (!bitmap_lookup(bitmap, (uint8_t)buf->ptr[i])) {
      buf->ptr[i] = replace_char;
    }
  }

  return status;
}

int strbuf_print_restricted(strbuf_t *buf, char const *s, char const *accept,
                            char replace_char) {
  if (accept == NULL || strcmp(accept, "") == 0 ||
      strchr(accept, replace_char) == NULL) {
    return EINVAL;
  }

  /* Create a bitmap so we can do an efficient "accept" lookup without
   * branching/looping. */
  uint64_t bitmap[4] = {0};
  for (size_t i = 0; accept[i] != 0; i++) {
    bitmap_set(bitmap, (uint8_t)accept[i]);
  }

  return strbuf_print_with_bitmap(buf, s, bitmap, replace_char);
}

int strbuf_print_sanitized(strbuf_t *buf, char const *s, char const *reject,
                           char replace_char) {
  if (reject == NULL || strcmp(reject, "") == 0 ||
      strchr(reject, replace_char) != NULL) {
    return EINVAL;
  }

  /* Create a bitmap so we can do an efficient "reject" lookup without
   * branching/looping. */
  uint64_t bitmap[4];
  memset(bitmap, -1, sizeof(bitmap));
  for (size_t i = 0; reject[i] != 0; i++) {
    bitmap_unset(bitmap, (uint8_t)reject[i]);
  }

  return strbuf_print_with_bitmap(buf, s, bitmap, replace_char);
}
