/**
 * Copyright 2026 Florian Forster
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
 **/

/* libFuzzer harness for the network plugin's parse_packet().
 *
 * The first input byte selects the receiving socket's configuration, the
 * remaining bytes are passed to parse_packet() as a received packet.
 *
 * To make it easier to write corpus files by hand, an input consisting of an
 * even number of hex digits, optionally followed by a newline, is decoded
 * first, e.g.
 *   echo 000000000e6c6f63616c686f737400 >corpus/host
 * The first decoded byte is the configuration byte.
 *
 * Build with (see configure.ac):
 *   ./configure CC=clang \
 *     CFLAGS="-g -O1 -fsanitize=fuzzer-no-link,address,undefined" \
 *     LIB_FUZZING_ENGINE="-fsanitize=fuzzer,address,undefined"
 *   make fuzz_plugin_network
 *
 * Run with:
 *   ./fuzz_plugin_network -close_fd_mask=1 corpus/
 *
 * -close_fd_mask=1 silences the log messages that the mocked plugin_log()
 * prints to stdout for every rejected packet. */

#include "network.c" /* sic */

#include "plugin_mock.h"

#define FUZZ_USERNAME "fuzz"
#define FUZZ_PASSWORD "fuzz"

static fbhash_t *fuzz_userdb;

static void check_string(char const *s) {
  if (s == NULL || s[0] == 0)
    abort();
  /* Read the whole string so that the address sanitizer can check it. */
  volatile size_t len = strlen(s);
  (void)len;
}

static void check_labels(label_set_t labels) {
  for (size_t i = 0; i < labels.num; i++) {
    check_string(labels.ptr[i].name);
    check_string(labels.ptr[i].value);
  }
}

static void check_metric(metric_t const *m, metric_type_t type) {
  if (m->time == 0)
    abort();
  check_labels(m->label);

  /* Read the value so that the sanitizers can check it. */
  volatile uint64_t sink = 0;
  switch (type) {
  case METRIC_TYPE_GAUGE:
    sink = (uint64_t)isnan(m->value.gauge);
    break;
  case METRIC_TYPE_COUNTER:
    sink = m->value.counter;
    break;
  case METRIC_TYPE_COUNTER_FP:
    sink = (uint64_t)isnan(m->value.counter_fp);
    break;
  case METRIC_TYPE_UP_DOWN:
    sink = (uint64_t)m->value.up_down;
    break;
  case METRIC_TYPE_UP_DOWN_FP:
    sink = (uint64_t)isnan(m->value.up_down_fp);
    break;
  case METRIC_TYPE_UNTYPED:
    abort();
  }
  (void)sink;
}

/* fuzz_dispatch_metric_family checks the validity of the metric families that
 * parse_packet() dispatches, so that the fuzzer detects bad parses, not only
 * crashes. */
static int fuzz_dispatch_metric_family(metric_family_t const *fam) {
  check_string(fam->name);
  if (fam->resource.num == 0)
    abort();
  check_labels(fam->resource);

  switch (fam->type) {
  case METRIC_TYPE_GAUGE:
  case METRIC_TYPE_COUNTER:
  case METRIC_TYPE_COUNTER_FP:
  case METRIC_TYPE_UP_DOWN:
  case METRIC_TYPE_UP_DOWN_FP:
    break;
  default:
    abort();
  }

  for (size_t i = 0; i < fam->metric.num; i++)
    check_metric(fam->metric.ptr + i, fam->type);

  return 0;
}

static bool is_hex_string(uint8_t const *data, size_t size) {
  if (size != 0 && data[size - 1] == '\n') {
    size--;
  }

  /* Expect: even number of hex digits. */
  if (size < 2 || size % 2 != 0) {
    return false;
  }

  for (size_t i = 0; i < size; i++) {
    if (!isxdigit((int)data[i])) {
      return false;
    }
  }

  return true;
}

/* decode_hex_string returns an exactly sized buffer holding the decoded
 * bytes and stores its size in "ret_size". A trailing newline makes "size"
 * odd and is ignored by rounding down. */
static uint8_t *decode_hex_string(uint8_t const *data, size_t size,
                                  size_t *ret_size) {
  size_t out_sz = size / 2;

  uint8_t *out = malloc(out_sz);
  if (out == NULL)
    return NULL;

  for (size_t i = 0; i < out_sz; i++) {
    char hex[3] = {data[i * 2], data[i * 2 + 1], 0};
    out[i] = (uint8_t)strtol(hex, NULL, 16);
  }

  *ret_size = out_sz;
  return out;
}

/* LLVMFuzzerInitialize writes a user database with a single user, so that
 * signed and encrypted parts are verified and decrypted. */
int LLVMFuzzerInitialize(__attribute__((unused)) int *argc,
                         __attribute__((unused)) char ***argv) {
#if HAVE_GCRYPT_H
  if (network_init_gcrypt() != 0)
    abort();
#endif

  char file[] = "/tmp/fuzz_plugin_network.XXXXXX";
  int fd = mkstemp(file);
  if (fd < 0)
    abort();

  char const line[] = FUZZ_USERNAME ": " FUZZ_PASSWORD "\n";
  if (write(fd, line, strlen(line)) != (ssize_t)strlen(line))
    abort();
  close(fd);

  fuzz_userdb = fbh_create(file);
  unlink(file);
  if (fuzz_userdb == NULL)
    abort();

  fake_plugin_dispatch_metric_family(fuzz_dispatch_metric_family);

  return 0;
}

int LLVMFuzzerTestOneInput(uint8_t const *data, size_t size) {
  if (size < 1)
    return 0;

  /* parse_packet() decrypts in place, so pass it a copy. An exactly sized
   * heap allocation lets the address sanitizer catch reads past the end of
   * the packet. */
  uint8_t *buffer = NULL;
  size_t buffer_size = 0;
  if (is_hex_string(data, size)) {
    buffer = decode_hex_string(data, size, &buffer_size);
  } else {
    buffer = malloc(size);
    if (buffer != NULL) {
      memcpy(buffer, data, size);
      buffer_size = size;
    }
  }
  if (buffer == NULL)
    return 0;

  uint8_t flags = buffer[0];
  sockent_t se = {.type = SOCKENT_TYPE_SERVER};
#if HAVE_GCRYPT_H
  /* Bit 0: provide a user database, so signed and encrypted parts are
   * verified and decrypted instead of being accepted or discarded
   * unchecked. */
  se.data.server.userdb = (flags & 0x01) ? fuzz_userdb : NULL;
  /* Bits 1-2: minimum security level of accepted parts. */
  se.data.server.security_level = (flags >> 1) % 3;
#else
  (void)flags;
#endif

  parse_packet(&se, buffer + 1, buffer_size - 1, /* flags = */ 0,
               /* username = */ NULL, /* sender = */ NULL);

#if HAVE_GCRYPT_H
  /* Decrypting caches a cipher handle in the socket. */
  if (se.data.server.cypher != NULL)
    gcry_cipher_close(se.data.server.cypher);
#endif
  free(buffer);
  return 0;
}
