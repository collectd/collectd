/**
 * collectd - src/protocols_test.c
 * Copyright (C) 2026      Florian octo Forster
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; only version 2 of the License is applicable.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin St, Fifth Floor, Boston, MA  02110-1301 USA
 *
 * Authors:
 *   Florian octo Forster <octo at collectd.org>
 **/

#include "protocols.c" /* sic */
#include "testing.h"

/* Creates a temporary file with "content" and stores its name in "path". */
static int write_fixture(char *path, size_t path_size, char const *content) {
  ssnprintf(path, path_size, "/tmp/protocols_test.XXXXXX");

  int fd = mkstemp(path);
  if (fd < 0) {
    return -1;
  }

  int status = (write(fd, content, strlen(content)) < 0) ? -1 : 0;
  if (close(fd) != 0) {
    status = -1;
  }

  return status;
} /* int write_fixture */

static int expect_label(metric_t const *m, char const *name, char const *want) {
  if ((name == NULL) || (want == NULL)) {
    /* The family has no such label, or the case expects it to be unset. */
    if (name != NULL) {
      EXPECT_EQ_STR(NULL, metric_label_get(m, name));
    }
    return 0;
  }

  EXPECT_EQ_STR(want, metric_label_get(m, name));
  return 0;
} /* int expect_label */

DEF_TEST(read_file) {
  struct want_metric {
    int fam;
    char const *transport; /* network.transport */
    char const *direction; /* network.io.direction */
    char const *sub;       /* error.type, connection event, ICMP type, ... */
    char const *protocol;  /* catch-all only */
    char const *statistic; /* catch-all only */
    counter_t value;
  };

  struct {
    char const *name;
    char const *content;
    bool report_unmapped;
    char const *selected; /* Value selector, or NULL */
    int want_status;
    struct want_metric want[16];
    size_t want_num;
  } cases[] = {
      {
          .name = "mapped fields are reported by family",
          .content =
              "Ip: InReceives InHdrErrors InDiscards ReasmOKs FragCreates "
              "Forwarding OutRequests\n"
              "Ip: 101316 0 0 0 0 1 80310\n",
          .want_status = 0,
          .want =
              {
                  {FAM_PACKETS, "ipv4", "receive", NULL, NULL, NULL, 101316},
                  {FAM_ERRORS, "ipv4", "receive", "header", NULL, NULL, 0},
                  {FAM_DROPPED, "ipv4", "receive", NULL, NULL, NULL, 0},
                  {FAM_REASSEMBLY, NULL, NULL, "reassembled", NULL, NULL, 0},
                  {FAM_FRAGMENTATION, NULL, NULL, "created", NULL, NULL, 0},
              },
          .want_num = 5,
      },
      {
          .name = "unmapped fields are only reported with ReportUnmapped",
          .content = "Ip: InReceives OutRequests\n"
                     "Ip: 101316 80310\n",
          .report_unmapped = true,
          .want_status = 0,
          .want =
              {
                  {FAM_PACKETS, "ipv4", "receive", NULL, NULL, NULL, 101316},
                  {FAM_UNMAPPED, NULL, NULL, NULL, "ip", "out_requests", 80310},
              },
          .want_num = 2,
      },
      {
          .name = "configuration values are not reported",
          .content =
              "Tcp: RtoAlgorithm RtoMin RtoMax MaxConn CurrEstab ActiveOpens\n"
              "Tcp: 1 200 120000 -1 0 1958\n",
          .report_unmapped = true,
          .want_status = 0,
          .want =
              {
                  {FAM_CONNECTIONS, NULL, NULL, "active_open", NULL, NULL,
                   1958},
              },
          .want_num = 1,
      },
      {
          .name = "Tcp and Udp fields",
          .content =
              "Tcp: ActiveOpens AttemptFails EstabResets InSegs OutSegs "
              "RetransSegs InErrs InCsumErrors\n"
              "Tcp: 1958 5 755 97339 78352 41 0 0\n"
              "Udp: InDatagrams NoPorts RcvbufErrors SndbufErrors InCsumErrors "
              "IgnoredMulti\n"
              "Udp: 3790 0 0 0 0 0\n",
          .want_status = 0,
          .want =
              {
                  {FAM_CONNECTIONS, NULL, NULL, "active_open", NULL, NULL,
                   1958},
                  {FAM_CONNECTIONS, NULL, NULL, "attempt_failed", NULL, NULL,
                   5},
                  {FAM_CONNECTIONS, NULL, NULL, "reset", NULL, NULL, 755},
                  {FAM_PACKETS, "tcp", "receive", NULL, NULL, NULL, 97339},
                  {FAM_PACKETS, "tcp", "transmit", NULL, NULL, NULL, 78352},
                  {FAM_RETRANSMITS, NULL, NULL, NULL, NULL, NULL, 41},
                  {FAM_ERRORS, "tcp", "receive", "generic", NULL, NULL, 0},
                  {FAM_ERRORS, "tcp", "receive", "checksum", NULL, NULL, 0},
                  {FAM_PACKETS, "udp", "receive", NULL, NULL, NULL, 3790},
                  {FAM_ERRORS, "udp", "receive", "port_unreachable", NULL, NULL,
                   0},
                  {FAM_ERRORS, "udp", "receive", "receive_buffer_full", NULL,
                   NULL, 0},
                  {FAM_ERRORS, "udp", "transmit", "send_buffer_full", NULL,
                   NULL, 0},
                  {FAM_ERRORS, "udp", "receive", "checksum", NULL, NULL, 0},
                  {FAM_DROPPED, "udp", "receive", NULL, NULL, NULL, 0},
              },
          .want_num = 14,
      },
      {
          .name = "Icmp fields",
          .content = "Icmp: InMsgs InErrors InEchos InEchoReps OutMsgs "
                     "OutRateLimitHost\n"
                     "Icmp: 12 1 8 2 9 0\n",
          .want_status = 0,
          .want =
              {
                  {FAM_PACKETS, "icmp", "receive", NULL, NULL, NULL, 12},
                  {FAM_ERRORS, "icmp", "receive", "generic", NULL, NULL, 1},
                  {FAM_ICMP_MESSAGES, NULL, "receive", "echo_request", NULL,
                   NULL, 8},
                  {FAM_ICMP_MESSAGES, NULL, "receive", "echo_reply", NULL, NULL,
                   2},
                  {FAM_PACKETS, "icmp", "transmit", NULL, NULL, NULL, 9},
                  {FAM_ERRORS, "icmp", "transmit", "rate_limit_host", NULL,
                   NULL, 0},
              },
          .want_num = 6,
      },
      {
          .name = "IcmpMsg falls through to the catch-all",
          .content = "IcmpMsg: InType3\n"
                     "IcmpMsg: 1\n",
          .report_unmapped = true,
          .want_status = 0,
          .want =
              {
                  {FAM_UNMAPPED, NULL, NULL, NULL, "icmp_msg", "in_type3", 1},
              },
          .want_num = 1,
      },
      {
          .name = "catch-all label values are snake_case",
          .content = "TcpExt: SyncookiesSent TCPSynRetrans ListenDrops\n"
                     "TcpExt: 0 8 0\n",
          .report_unmapped = true,
          .want_status = 0,
          .want =
              {
                  {FAM_UNMAPPED, NULL, NULL, NULL, "tcp_ext", "syncookies_sent",
                   0},
                  {FAM_UNMAPPED, NULL, NULL, NULL, "tcp_ext", "tcp_syn_retrans",
                   8},
                  {FAM_UNMAPPED, NULL, NULL, NULL, "tcp_ext", "listen_drops",
                   0},
              },
          .want_num = 3,
      },
      {
          .name = "non-numeric value is skipped",
          .content = "Tcp: InSegs\n"
                     "Tcp: foobar\n",
          .want_status = 0,
          .want_num = 0,
      },
      {
          .name = "value selector",
          .content = "Tcp: InSegs OutSegs\n"
                     "Tcp: 97339 78352\n",
          .selected = "Tcp:InSegs",
          .want_status = 0,
          .want =
              {
                  {FAM_PACKETS, "tcp", "receive", NULL, NULL, NULL, 97339},
              },
          .want_num = 1,
      },
      {
          .name = "protocol names in keys and values lines don't match",
          .content = "Tcp: InSegs\n"
                     "Udp: 42\n",
          .want_status = -1,
          .want_num = 0,
      },
  };

  /* The family definitions are the plugin's public interface. */
  EXPECT_EQ_STR("system.network.linux.protocol.packets",
                fams_template[FAM_PACKETS].name);
  EXPECT_EQ_STR("{packet}", fams_template[FAM_PACKETS].unit);
  EXPECT_EQ_INT(METRIC_TYPE_COUNTER, fams_template[FAM_PACKETS].type);
  EXPECT_EQ_STR("system.network.linux.protocol.errors",
                fams_template[FAM_ERRORS].name);
  EXPECT_EQ_STR("{error}", fams_template[FAM_ERRORS].unit);
  EXPECT_EQ_INT(METRIC_TYPE_COUNTER, fams_template[FAM_ERRORS].type);
  EXPECT_EQ_STR("system.network.linux.protocol.dropped",
                fams_template[FAM_DROPPED].name);
  EXPECT_EQ_STR("{packet}", fams_template[FAM_DROPPED].unit);
  EXPECT_EQ_INT(METRIC_TYPE_COUNTER, fams_template[FAM_DROPPED].type);
  EXPECT_EQ_STR("system.network.linux.tcp.connections",
                fams_template[FAM_CONNECTIONS].name);
  EXPECT_EQ_STR("{connection}", fams_template[FAM_CONNECTIONS].unit);
  EXPECT_EQ_INT(METRIC_TYPE_COUNTER, fams_template[FAM_CONNECTIONS].type);
  EXPECT_EQ_STR("system.network.linux.tcp.retransmits",
                fams_template[FAM_RETRANSMITS].name);
  EXPECT_EQ_STR("{segment}", fams_template[FAM_RETRANSMITS].unit);
  EXPECT_EQ_INT(METRIC_TYPE_COUNTER, fams_template[FAM_RETRANSMITS].type);
  EXPECT_EQ_STR("system.network.linux.ip.reassembly",
                fams_template[FAM_REASSEMBLY].name);
  EXPECT_EQ_STR("{datagram}", fams_template[FAM_REASSEMBLY].unit);
  EXPECT_EQ_INT(METRIC_TYPE_COUNTER, fams_template[FAM_REASSEMBLY].type);
  EXPECT_EQ_STR("system.network.linux.ip.fragmentation",
                fams_template[FAM_FRAGMENTATION].name);
  EXPECT_EQ_STR("{packet}", fams_template[FAM_FRAGMENTATION].unit);
  EXPECT_EQ_INT(METRIC_TYPE_COUNTER, fams_template[FAM_FRAGMENTATION].type);
  EXPECT_EQ_STR("system.network.linux.icmp.messages",
                fams_template[FAM_ICMP_MESSAGES].name);
  EXPECT_EQ_STR("{message}", fams_template[FAM_ICMP_MESSAGES].unit);
  EXPECT_EQ_INT(METRIC_TYPE_COUNTER, fams_template[FAM_ICMP_MESSAGES].type);
  EXPECT_EQ_STR("system.network.linux.protocol.statistic",
                fams_template[FAM_UNMAPPED].name);
  EXPECT_EQ_STR("1", fams_template[FAM_UNMAPPED].unit);
  EXPECT_EQ_INT(METRIC_TYPE_COUNTER, fams_template[FAM_UNMAPPED].type);

  char fixture[PATH_MAX];
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].name);

    CHECK_ZERO(write_fixture(fixture, sizeof(fixture), cases[i].content));
    CHECK_ZERO(protocols_init());

    report_unmapped = cases[i].report_unmapped;
    if (cases[i].selected != NULL) {
      values_list = ignorelist_create(/* invert = */ 1);
      CHECK_NOT_NULL(values_list);
      CHECK_ZERO(ignorelist_add(values_list, cases[i].selected));
    }

    metric_family_t fams[FAM_MAX];
    memcpy(fams, fams_template, sizeof(fams));

    EXPECT_EQ_INT(cases[i].want_status, read_file(fixture, fams));

    size_t next[FAM_MAX] = {0};
    for (size_t j = 0; j < cases[i].want_num; j++) {
      struct want_metric const *want = &cases[i].want[j];

      CHECK_NOT_NULL(fams[want->fam].metric.ptr);
      metric_t const *m = fams[want->fam].metric.ptr + next[want->fam];
      next[want->fam]++;

      CHECK_ZERO(expect_label(m, transport_label, want->transport));
      CHECK_ZERO(expect_label(m, direction_label, want->direction));
      CHECK_ZERO(expect_label(m, protocols_sub_label(want->fam), want->sub));
      CHECK_ZERO(expect_label(m, protocol_label, want->protocol));
      CHECK_ZERO(expect_label(m, statistic_label, want->statistic));
      EXPECT_EQ_UINT64(want->value, m->value.counter);
    }

    for (int fam = 0; fam < FAM_MAX; fam++) {
      EXPECT_EQ_UINT64(next[fam], fams[fam].metric.num);
      metric_family_metric_reset(&fams[fam]);
    }

    unlink(fixture);

    if (values_list != NULL) {
      ignorelist_free(values_list);
      values_list = NULL;
    }
  }

  return 0;
} /* DEF_TEST(read_file) */

int main(void) {
  RUN_TEST(read_file);

  END_TEST;
}
