/**
 * collectd - src/tcpconns_test.c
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

#include "tcpconns.c" /* sic */
#include "testing.h"

/* Returns the value of the metric with the given state and port label, or -1
 * if there is no such metric. A NULL port_label selects the summary. */
static int64_t get_count(metric_family_t const *fam, char const *state,
                         char const *port_label, char const *port) {
  for (size_t i = 0; i < fam->metric.num; i++) {
    metric_t const *m = fam->metric.ptr + i;

    char const *got_state = metric_label_get(m, "network.connection.state");
    char const *local = metric_label_get(m, "network.local.port");
    char const *peer = metric_label_get(m, "network.peer.port");
    if (got_state == NULL || strcmp(got_state, state) != 0)
      continue;

    if (port_label == NULL) {
      if (local == NULL && peer == NULL)
        return m->value.up_down;
      continue;
    }

    char const *got_port = metric_label_get(m, port_label);
    if (got_port != NULL && strcmp(got_port, port) == 0)
      return m->value.up_down;
  }
  return -1;
}

DEF_TEST(conn_append_all) {
  EXPECT_EQ_INT(0, conn_config("AllPortsSummary", "true"));
  EXPECT_EQ_INT(0, conn_config("ListeningPorts", "true"));
  EXPECT_EQ_INT(0, conn_config("RemotePort", "443"));
  conn_reset_port_entry();

  uint8_t established = 0;
  for (int i = TCP_STATE_MIN; i <= TCP_STATE_MAX; i++) {
    if (strcmp(tcp_state[i], "established") == 0)
      established = (uint8_t)i;
  }

  /* The listening socket must be seen first for its port to be counted. */
  EXPECT_EQ_INT(0, conn_handle_ports(22, 0, TCP_STATE_LISTEN));
  EXPECT_EQ_INT(0, conn_handle_ports(22, 50000, established));
  EXPECT_EQ_INT(0, conn_handle_ports(50001, 443, established));

  metric_family_t fam = {
      .name = "system.network.connection.count",
      .type = METRIC_TYPE_UP_DOWN,
  };
  conn_append_all(&fam);

  /* summary, local port 22, remote port 443 */
  EXPECT_EQ_INT(3 * (TCP_STATE_MAX - TCP_STATE_MIN + 1), (int)fam.metric.num);
  for (size_t i = 0; i < fam.metric.num; i++) {
    EXPECT_EQ_STR("tcp",
                  metric_label_get(fam.metric.ptr + i, "network.transport"));
  }

  EXPECT_EQ_INT(2, (int)get_count(&fam, "established", NULL, NULL));
  EXPECT_EQ_INT(1, (int)get_count(&fam, "listen", NULL, NULL));
  EXPECT_EQ_INT(
      1, (int)get_count(&fam, "established", "network.local.port", "22"));
  EXPECT_EQ_INT(1, (int)get_count(&fam, "listen", "network.local.port", "22"));
  EXPECT_EQ_INT(
      1, (int)get_count(&fam, "established", "network.peer.port", "443"));
  EXPECT_EQ_INT(0,
                (int)get_count(&fam, "time_wait", "network.peer.port", "443"));

  metric_family_metric_reset(&fam);
  return 0;
}

#if KERNEL_LINUX
DEF_TEST(conn_handle_line) {
  conn_reset_port_entry();

  char header[] = "  sl  local_address rem_address   st tx_queue rx_queue tr "
                  "tm->when retrnsmt   uid  timeout inode\n";
  EXPECT_EQ_INT(-1, conn_handle_line(header));

  /* port 22 (0x0016), state 3 (SYN_RECV) */
  char line[] =
      "   0: 0100007F:0016 0100007F:C350 03 00000000:00000000 "
      "00:00000000 00000000     0        0 12345 1 0000000000000000\n";
  EXPECT_EQ_INT(0, conn_handle_line(line));
  EXPECT_EQ_INT(1, (int)count_total[3]);
  EXPECT_EQ_STR("syn_received", tcp_state[3]);

  return 0;
}
#endif

int main(void) {
  RUN_TEST(conn_append_all);
#if KERNEL_LINUX
  RUN_TEST(conn_handle_line);
#endif

  END_TEST;
}
