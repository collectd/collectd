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

/* libFuzzer harness for lcc_network_parse().
 *
 * The first input byte selects the parse options, the remaining bytes are
 * passed to lcc_network_parse() as a network packet.
 *
 * Build with (see configure.ac):
 *   ./configure CC=clang \
 *     CFLAGS="-g -O1 -fsanitize=fuzzer-no-link,address,undefined" \
 *     LIB_FUZZING_ENGINE="-fsanitize=fuzzer,address,undefined"
 *   make fuzz_libcollectd_network_parse
 *
 * Run with:
 *   ./fuzz_libcollectd_network_parse -close_fd_mask=3 corpus/
 *
 * -close_fd_mask=3 silences the parser's debug output on stdout and stderr. */

#include "collectd/lcc_features.h"
#include "collectd/network_parse.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define FUZZ_USERNAME "fuzz"
#define FUZZ_PASSWORD "fuzz"

static char const *fuzz_password_lookup(char const *username) {
  if (strcmp(username, FUZZ_USERNAME) == 0)
    return FUZZ_PASSWORD;
  return NULL;
}

static void check_name(char const *name) {
  if (strnlen(name, LCC_NAME_LEN) >= LCC_NAME_LEN)
    abort();
}

/* fuzz_writer checks the invariants of the value lists passed to the writer
 * callback, so that the fuzzer detects bad parses, not only crashes. */
static int fuzz_writer(lcc_value_list_t const *vl) {
  lcc_identifier_t const *id = &vl->identifier;
  check_name(id->host);
  check_name(id->plugin);
  check_name(id->plugin_instance);
  check_name(id->type);
  check_name(id->type_instance);

  /* Read every value so that the address sanitizer can check the arrays. */
  uint64_t sum = 0;
  for (size_t i = 0; i < vl->values_len; i++) {
    switch (vl->values_types[i]) {
    case LCC_TYPE_COUNTER:
      sum += vl->values[i].counter;
      break;
    case LCC_TYPE_GAUGE:
      sum += (uint64_t)(vl->values[i].gauge != 0.0);
      break;
    case LCC_TYPE_DERIVE:
      sum += (uint64_t)vl->values[i].derive;
      break;
    case LCC_TYPE_ABSOLUTE:
      sum += vl->values[i].absolute;
      break;
    default:
      abort();
    }
  }

  /* Don't let the compiler optimize the reads away. */
  volatile uint64_t sink = sum;
  (void)sink;
  return 0;
}

int LLVMFuzzerTestOneInput(uint8_t const *data, size_t size) {
  if (size < 1)
    return 0;

  uint8_t flags = data[0];
  lcc_network_parse_options_t opts = {
      .writer = fuzz_writer,
      /* Bit 0: provide passwords, so signed and encrypted parts are checked
       * and decrypted instead of being handled as unsigned or skipped. */
      .password_lookup = (flags & 0x01) ? fuzz_password_lookup : NULL,
      /* Bits 1-2: minimum security level for values to reach the writer. */
      .security_level = (lcc_security_level_t)((flags >> 1) % 3),
  };

  /* lcc_network_parse() takes a non-const buffer, but libFuzzer's input must
   * not be modified. */
  size_t buffer_size = size - 1;
  void *buffer = malloc(buffer_size);
  if (buffer == NULL)
    return 0;
  memcpy(buffer, data + 1, buffer_size);

  lcc_network_parse(buffer, buffer_size, opts);

  free(buffer);
  return 0;
}
