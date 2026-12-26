/**
 * collectd - src/notify_nagios_test.c
 * Copyright (C) 2026       Florian octo Forster
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 *
 * Authors:
 *   Florian octo Forster <octo at collectd.org>
 **/

#include "notify_nagios.c"
#include "testing.h"

DEF_TEST(nagios_format) {
  struct {
    char const *host;
    char const *plugin;
    char const *plugin_instance;
    char const *type;
    char const *type_instance;
    int severity;
    char const *message;
    size_t buffer_size;
    char const *want;
    int want_status;
  } cases[] = {
      /* Severity NOTIF_OKAY maps to the Nagios status code 0. */
      {
          .host = "example.com",
          .plugin = "cpu",
          .plugin_instance = "0",
          .type = "percent",
          .type_instance = "user",
          .severity = NOTIF_OKAY,
          .message = "Everything is fine.",
          .buffer_size = 4096,
          .want = "[1234567890] PROCESS_SERVICE_CHECK_RESULT;example.com;"
                  "cpu-0/percent-user;0;Everything is fine.\n",
      },
      /* Empty instances are omitted from the service description. */
      {
          .host = "example.com",
          .plugin = "load",
          .plugin_instance = "",
          .type = "load",
          .type_instance = "",
          .severity = NOTIF_WARNING,
          .message = "Load average is high.",
          .buffer_size = 4096,
          .want = "[1234567890] PROCESS_SERVICE_CHECK_RESULT;example.com;"
                  "load/load;1;Load average is high.\n",
      },
      /* Severity NOTIF_FAILURE maps to the Nagios status code 2. */
      {
          .host = "example.com",
          .plugin = "df",
          .plugin_instance = "sda1",
          .type = "df_complex",
          .type_instance = "free",
          .severity = NOTIF_FAILURE,
          .message = "Running out of disk space.",
          .buffer_size = 4096,
          .want = "[1234567890] PROCESS_SERVICE_CHECK_RESULT;example.com;"
                  "df-sda1/df_complex-free;2;Running out of disk space.\n",
      },
      /* Unknown severities map to the Nagios status code 3. */
      {
          .host = "example.com",
          .plugin = "memory",
          .plugin_instance = "",
          .type = "memory",
          .type_instance = "",
          .severity = 0,
          .message = "Unknown state.",
          .buffer_size = 4096,
          .want = "[1234567890] PROCESS_SERVICE_CHECK_RESULT;example.com;"
                  "memory/memory;3;Unknown state.\n",
      },
      /* Semicolons in the host and service description would split the
       * fields of the command. */
      {
          .host = "host;name",
          .plugin = "pl;ugin",
          .plugin_instance = "",
          .type = "t;ype",
          .type_instance = "",
          .severity = NOTIF_OKAY,
          .message = "a message with; semicolons",
          .buffer_size = 4096,
          .want = "[1234567890] PROCESS_SERVICE_CHECK_RESULT;host_name;"
                  "pl_ugin/t_ype;0;a message with; semicolons\n",
      },
      /* Line breaks in the message would inject further commands. */
      {
          .host = "example.com",
          .plugin = "cpu",
          .plugin_instance = "0",
          .type = "cpu",
          .type_instance = "user",
          .severity = NOTIF_OKAY,
          .message = "line one\nline two\r\nline three",
          .buffer_size = 4096,
          .want = "[1234567890] PROCESS_SERVICE_CHECK_RESULT;example.com;"
                  "cpu-0/cpu-user;0;line one line two  line three\n",
      },
      /* Any control character is replaced, not only line breaks. */
      {
          .host = "example.com",
          .plugin = "interface",
          .plugin_instance = "eth0",
          .type = "if_octets",
          .type_instance = "",
          .severity = NOTIF_WARNING,
          .message = "col1\tcol2\acol3\vcol4\fcol5",
          .buffer_size = 4096,
          .want = "[1234567890] PROCESS_SERVICE_CHECK_RESULT;example.com;"
                  "interface-eth0/if_octets;1;col1 col2 col3 col4 col5\n",
      },
      /* Multi-byte UTF-8 sequences pass through unchanged. */
      {
          .host = "example.com",
          .plugin = "sensors",
          .plugin_instance = "coretemp-isa-0000",
          .type = "temperature",
          .type_instance = "temp1",
          .severity = NOTIF_OKAY,
          .message = "Größe: 42°C",
          .buffer_size = 4096,
          .want = "[1234567890] PROCESS_SERVICE_CHECK_RESULT;example.com;"
                  "sensors-coretemp-isa-0000/temperature-temp1;0;Größe: 42°C\n",
      },
      /* A too small buffer truncates the command, which still ends with a
       * line break. */
      {
          .host = "example.com",
          .plugin = "df",
          .plugin_instance = "sda1",
          .type = "df_complex",
          .type_instance = "free",
          .severity = 0,
          .message = "Free space is running low on /data",
          .buffer_size = 64,
          .want_status = ENOSPC, /* message got truncated */
      },
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    notification_t n = {0};
    char buffer[4096];

    printf("# case %zu: host \"%s\", plugin \"%s\", message \"%s\"\n", i,
           cases[i].host, cases[i].plugin, cases[i].message);

    n.severity = cases[i].severity;
    n.time = DOUBLE_TO_CDTIME_T(1234567890);
    sstrncpy(n.host, cases[i].host, sizeof(n.host));
    sstrncpy(n.plugin, cases[i].plugin, sizeof(n.plugin));
    sstrncpy(n.plugin_instance, cases[i].plugin_instance,
             sizeof(n.plugin_instance));
    sstrncpy(n.type, cases[i].type, sizeof(n.type));
    sstrncpy(n.type_instance, cases[i].type_instance, sizeof(n.type_instance));
    sstrncpy(n.message, cases[i].message, sizeof(n.message));

    strbuf_t b = STRBUF_CREATE_FIXED(buffer, cases[i].buffer_size);

    EXPECT_EQ_INT(cases[i].want_status, nagios_format(&b, &n));
    if (cases[i].want_status == 0) {
      EXPECT_EQ_STR(cases[i].want, buffer);
    }
  }

  return 0;
}

int main(void) {
  RUN_TEST(nagios_format);
  END_TEST;
}
