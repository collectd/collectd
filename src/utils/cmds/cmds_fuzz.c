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

/* libFuzzer harness for cmd_parse(), the parser of the plain text protocol
 * used by the unixsock and exec plugins (PUTVAL, PUTMETRIC, GETVAL, ...).
 *
 * The first input byte selects the parse options, the remaining bytes are
 * passed to cmd_parse() as a NUL-terminated command line.
 *
 * The plugin mock only knows the type "MAGIC", so PUTVAL commands need an
 * identifier like "host/plugin/MAGIC" to get past the type lookup.
 *
 * Build with (see configure.ac):
 *   ./configure CC=clang \
 *     CFLAGS="-g -O1 -fsanitize=fuzzer-no-link,address,undefined" \
 *     LIB_FUZZING_ENGINE="-fsanitize=fuzzer,address,undefined"
 *   make fuzz_utils_cmds
 *
 * Run with:
 *   ./fuzz_utils_cmds -close_fd_mask=1 corpus/
 *
 * -close_fd_mask=1 silences the plugin mock's log messages on stdout. */

#include "collectd.h"

#include "utils/cmds/cmds.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* fuzz_error formats every error message, so that the sanitizers check the
 * format strings and their arguments. */
static void fuzz_error(__attribute__((unused)) void *ud,
                       __attribute__((unused)) cmd_status_t status,
                       char const *format, va_list ap) {
  char buffer[1024];
  vsnprintf(buffer, sizeof(buffer), format, ap);
}

static void check_string(char const *s) {
  if (s == NULL)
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

static void check_metric(metric_t const *m) {
  if (m == NULL || m->family == NULL)
    abort();
  check_string(m->family->name);
  check_labels(m->label);
}

/* check_cmd checks the invariants of successfully parsed commands, so that
 * the fuzzer detects bad parses, not only crashes. */
static void check_cmd(cmd_t const *cmd) {
  switch (cmd->type) {
  case CMD_FLUSH:
    for (size_t i = 0; i < cmd->cmd.flush.identifiers_num; i++) {
      check_string(cmd->cmd.flush.identifiers[i].host);
      check_string(cmd->cmd.flush.identifiers[i].plugin);
      check_string(cmd->cmd.flush.identifiers[i].type);
    }
    break;
  case CMD_GETVAL:
    check_string(cmd->cmd.getval.raw_identifier);
    check_metric(cmd->cmd.getval.metric);
    break;
  case CMD_LISTVAL:
    break;
  case CMD_PUTVAL:
    /* "PUTVAL <identifier> <option>" without values is accepted, so vl_num
     * may be zero. */
    check_string(cmd->cmd.putval.raw_identifier);
    for (size_t i = 0; i < cmd->cmd.putval.vl_num; i++) {
      value_list_t const *vl = cmd->cmd.putval.vl + i;
      if (vl->values == NULL || vl->values_len == 0)
        abort();
      /* Read the last value so that the address sanitizer checks the size
       * of the array. */
      volatile value_t v = vl->values[vl->values_len - 1];
      (void)v;
    }
    break;
  case CMD_PUTMETRIC: {
    metric_family_t const *fam = cmd->cmd.putmetric.family;
    if (fam == NULL || fam->metric.num != 1)
      abort();
    check_string(fam->name);
    check_labels(fam->resource);
    check_metric(fam->metric.ptr);
    break;
  }
  case CMD_UNKNOWN:
    /* cmd_parse() returned CMD_OK, so the command must be known. */
    abort();
  }
}

int LLVMFuzzerTestOneInput(uint8_t const *data, size_t size) {
  if (size < 1)
    return 0;

  uint8_t flags = data[0];
  cmd_options_t opts = {
      /* Bit 0: make the host part of identifiers optional. */
      .identifier_default_host = (flags & 0x01) ? "fuzz-host" : NULL,
  };
  cmd_error_handler_t err = {
      .cb = fuzz_error,
  };

  /* cmd_parse() modifies the buffer and expects a NUL-terminated string.
   * libFuzzer's input must not be modified and is not NUL-terminated. */
  size_t buffer_size = size;
  char *buffer = malloc(buffer_size);
  if (buffer == NULL)
    return 0;
  memcpy(buffer, data + 1, size - 1);
  buffer[size - 1] = 0;

  cmd_t cmd = {0};
  if (cmd_parse(buffer, &cmd, &opts, &err) == CMD_OK)
    check_cmd(&cmd);
  cmd_destroy(&cmd);

  free(buffer);
  return 0;
}
