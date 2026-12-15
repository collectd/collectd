/**
 * collectd - src/chrony_test.c
 * Copyright (C) 2026  Thomas Mieslinger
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
 *   Thomas Mieslinger <thomas at mieslinger.de>
 **/

#include "chrony.c" /* sic */
#include "testing.h"

static void put_u32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}

static void put_u64(uint8_t *p, uint64_t v) {
  put_u32(p, (uint32_t)(v >> 32));
  put_u32(p + 4, (uint32_t)v);
}

DEF_TEST(parse_server_stats) {
  uint8_t buf[CHRONY_MAX_REPLY_DATA] = {0};
  chrony_server_stats_t got = {0};

  // RPY_SERVER_STATS4: 17 counters with 64 bits.
  for (size_t i = 0; i < 17; i++) {
    put_u64(buf + 8 * i, 0x100000000ULL + i);
  }
  CHECK_ZERO(chrony_parse_server_stats(RPY_SERVER_STATS4, buf, 17 * 8, &got));
  EXPECT_EQ_INT(4, got.version);
  EXPECT_EQ_UINT64(0x100000000ULL, got.ntp_hits);
  EXPECT_EQ_UINT64(0x100000001ULL, got.nke_hits);
  EXPECT_EQ_UINT64(0x100000002ULL, got.cmd_hits);
  EXPECT_EQ_UINT64(0x100000003ULL, got.ntp_drops);
  EXPECT_EQ_UINT64(0x100000006ULL, got.log_drops);
  EXPECT_EQ_UINT64(0x100000007ULL, got.ntp_auth_hits);
  EXPECT_EQ_UINT64(0x100000008ULL, got.ntp_interleaved_hits);
  EXPECT_EQ_UINT64(0x100000009ULL, got.ntp_timestamps);
  EXPECT_EQ_UINT64(0x10000000aULL, got.ntp_span_seconds);
  EXPECT_EQ_UINT64(0x10000000bULL, got.ntp_daemon_rx_timestamps);
  EXPECT_EQ_UINT64(0x100000010ULL, got.ntp_hw_tx_timestamps);

  // A reply that is too short is an error.
  EXPECT_EQ_INT(CHRONY_RC_FAIL, chrony_parse_server_stats(RPY_SERVER_STATS4,
                                                          buf, 16 * 8, &got));

  // RPY_SERVER_STATS3: 11 counters with 32 bits.
  memset(buf, 0, sizeof(buf));
  for (size_t i = 0; i < 11; i++) {
    put_u32(buf + 4 * i, 100 + i);
  }
  CHECK_ZERO(chrony_parse_server_stats(RPY_SERVER_STATS3, buf, 11 * 4, &got));
  EXPECT_EQ_INT(3, got.version);
  EXPECT_EQ_UINT64(100, got.ntp_hits);
  EXPECT_EQ_UINT64(102, got.cmd_hits);
  EXPECT_EQ_UINT64(106, got.log_drops);
  EXPECT_EQ_UINT64(110, got.ntp_span_seconds);
  EXPECT_EQ_UINT64(0, got.ntp_daemon_rx_timestamps);

  // RPY_SERVER_STATS2: 8 counters with 32 bits.
  CHECK_ZERO(chrony_parse_server_stats(RPY_SERVER_STATS2, buf, 8 * 4, &got));
  EXPECT_EQ_INT(2, got.version);
  EXPECT_EQ_UINT64(107, got.ntp_auth_hits);
  EXPECT_EQ_UINT64(0, got.ntp_interleaved_hits);

  // RPY_SERVER_STATS: ntp_hits, cmd_hits, ntp_drops, cmd_drops, log_drops.
  CHECK_ZERO(chrony_parse_server_stats(RPY_SERVER_STATS, buf, 5 * 4, &got));
  EXPECT_EQ_INT(1, got.version);
  EXPECT_EQ_UINT64(100, got.ntp_hits);
  EXPECT_EQ_UINT64(101, got.cmd_hits);
  EXPECT_EQ_UINT64(102, got.ntp_drops);
  EXPECT_EQ_UINT64(103, got.cmd_drops);
  EXPECT_EQ_UINT64(104, got.log_drops);
  EXPECT_EQ_UINT64(0, got.nke_hits);

  // An unknown reply is an error.
  EXPECT_EQ_INT(CHRONY_RC_FAIL,
                chrony_parse_server_stats(RPY_TRACKING, buf, 17 * 8, &got));
  return 0;
}

static void put_client(uint8_t *p, uint32_t ntp_hits, uint32_t nke_hits,
                       uint32_t ntp_drops, int8_t ntp_interval,
                       uint32_t last_ntp_hit_ago) {
  memset(p, 0, CHRONY_CLIENT_SIZE);
  put_u32(p + 20, ntp_hits);
  put_u32(p + 24, nke_hits);
  put_u32(p + 32, ntp_drops);
  p[44] = (uint8_t)ntp_interval;
  put_u32(p + 48, last_ntp_hit_ago);
}

DEF_TEST(parse_clients) {
  uint8_t buf[CHRONY_MAX_REPLY_DATA] = {0};
  put_u32(buf, 20);    // n_indices
  put_u32(buf + 4, 9); // next_index
  put_u32(buf + 8, 2); // n_clients
  put_client(buf + 12, 10, 1, 3, 4, 100);
  put_client(buf + 12 + CHRONY_CLIENT_SIZE, 5, 0, 0, 127, 0xffffffff);

  uint32_t n_indices = 0, next_index = 0;
  chrony_client_t clients[CHRONY_MAX_CLIENT_ACCESSES];
  size_t clients_num = 0;
  size_t len = 12 + 2 * CHRONY_CLIENT_SIZE;

  CHECK_ZERO(chrony_parse_clients(buf, len, &n_indices, &next_index, clients,
                                  &clients_num));
  EXPECT_EQ_INT(20, n_indices);
  EXPECT_EQ_INT(9, next_index);
  EXPECT_EQ_INT(2, clients_num);
  EXPECT_EQ_INT(10, clients[0].ntp_hits);
  EXPECT_EQ_INT(1, clients[0].nke_hits);
  EXPECT_EQ_INT(3, clients[0].ntp_drops);
  EXPECT_EQ_INT(4, clients[0].ntp_interval);
  EXPECT_EQ_INT(100, clients[0].last_ntp_hit_ago);
  EXPECT_EQ_INT(127, clients[1].ntp_interval);
  EXPECT_EQ_UINT64(0xffffffff, clients[1].last_ntp_hit_ago);

  // The reply is shorter than n_clients records.
  EXPECT_EQ_INT(CHRONY_RC_FAIL,
                chrony_parse_clients(buf, len - 1, &n_indices, &next_index,
                                     clients, &clients_num));

  // More than CHRONY_MAX_CLIENT_ACCESSES records.
  put_u32(buf + 8, CHRONY_MAX_CLIENT_ACCESSES + 1);
  EXPECT_EQ_INT(CHRONY_RC_FAIL,
                chrony_parse_clients(buf, sizeof(buf), &n_indices, &next_index,
                                     clients, &clients_num));
  return 0;
}

DEF_TEST(clients_add) {
  chrony_clients_stats_t s = {0};

  // NTP client: last request 100 s ago, interval 2^4 = 16 s, no drops.
  chrony_clients_add(&s, &(chrony_client_t){.ntp_hits = 10,
                                            .ntp_interval = 4,
                                            .last_ntp_hit_ago = 100});
  // NTS client without NTP requests: counted, but in no distribution.
  chrony_clients_add(&s, &(chrony_client_t){.nke_hits = 1,
                                            .ntp_interval = 127,
                                            .last_ntp_hit_ago = 0xffffffff});
  // Client with dropped requests only.
  chrony_clients_add(&s, &(chrony_client_t){.ntp_drops = 3,
                                            .ntp_interval = 127,
                                            .last_ntp_hit_ago = 0xffffffff});
  // NTP client with unknown last request and interval.
  chrony_clients_add(&s, &(chrony_client_t){.ntp_hits = 5,
                                            .ntp_interval = 127,
                                            .last_ntp_hit_ago = 0xffffffff});

  EXPECT_EQ_UINT64(3, s.ntp_clients);
  EXPECT_EQ_UINT64(1, s.nts_clients);

  // Drops buckets: 0, 1, 2, 5, 10, 50, 100.
  EXPECT_EQ_UINT64(3, s.drops.total);
  EXPECT_EQ_UINT64(2, s.drops.buckets[0]);
  EXPECT_EQ_UINT64(2, s.drops.buckets[2]);
  EXPECT_EQ_UINT64(3, s.drops.buckets[3]);
  EXPECT_EQ_UINT64(3, s.drops.buckets[6]);

  // Time buckets: 1, 5, 30, 60, 300, 1800, 3600, 21600, 86400.
  EXPECT_EQ_UINT64(1, s.last_request.total);
  EXPECT_EQ_UINT64(0, s.last_request.buckets[3]);
  EXPECT_EQ_UINT64(1, s.last_request.buckets[4]);
  EXPECT_EQ_UINT64(1, s.last_request.buckets[8]);

  EXPECT_EQ_UINT64(1, s.interval.total);
  EXPECT_EQ_UINT64(0, s.interval.buckets[1]);
  EXPECT_EQ_UINT64(1, s.interval.buckets[2]);
  return 0;
}

DEF_TEST(clients_done) {
  OK(!chrony_clients_done(0, 8, 20));
  OK(chrony_clients_done(16, 20, 20));
  // No progress or a step back ends the paging.
  OK(chrony_clients_done(8, 8, 20));
  OK(chrony_clients_done(8, 3, 20));
  return 0;
}

DEF_TEST(config_socket_and_host) {
  CHECK_ZERO(chrony_config("Socket", "/run/chrony/chronyd.sock"));
  EXPECT_EQ_INT(CHRONY_RC_OK, chrony_init());

  CHECK_ZERO(chrony_config("Host", "localhost"));
  EXPECT_EQ_INT(CHRONY_RC_FAIL, chrony_init());

  chrony_shutdown();
  EXPECT_EQ_PTR(NULL, g_chrony_socket_path);
  EXPECT_EQ_PTR(NULL, g_chrony_host);
  return 0;
}

/* put_float writes coef * 2^(exp - 25) in the Float format of chrony. The
 * coefficient is a signed 25 bit value. */
static void put_float(uint8_t *p, int32_t coef, int32_t exp) {
  put_u32(p, ((uint32_t)(exp & 0x7f) << 25) | ((uint32_t)coef & 0x1ffffff));
}

DEF_TEST(parse_ntp_data) {
  uint8_t buf[CHRONY_MAX_REPLY_DATA] = {0};
  put_float(buf + 72, 1 << 23, 1);     // offset 0.5 s
  put_float(buf + 76, 1 << 23, 0);     // peer delay 0.25 s
  put_float(buf + 80, 1 << 23, -1);    // peer dispersion 0.125 s
  put_float(buf + 84, 1 << 23, 2);     // response time 1 s
  put_float(buf + 88, -(1 << 23), -1); // jitter asymmetry -0.125
  put_u32(buf + 96, 7);                // total_tx_count
  put_u32(buf + 100, 6);               // total_rx_count

  chrony_ntp_data_t got = {0};
  CHECK_ZERO(chrony_parse_ntp_data(buf, 144, &got));
  EXPECT_EQ_DOUBLE(0.5, got.offset);
  EXPECT_EQ_DOUBLE(0.25, got.peer_delay);
  EXPECT_EQ_DOUBLE(0.125, got.peer_dispersion);
  EXPECT_EQ_DOUBLE(1.0, got.response_time);
  EXPECT_EQ_DOUBLE(-0.125, got.jitter_asymmetry);

  EXPECT_EQ_INT(CHRONY_RC_FAIL, chrony_parse_ntp_data(buf, 91, &got));
  return 0;
}

DEF_TEST(parse_auth_data) {
  uint8_t buf[CHRONY_MAX_REPLY_DATA] = {0};
  buf[1] = 2;           // mode NTS
  buf[3] = 15;          // key type
  put_u32(buf + 4, 42); // key id
  buf[8] = 1;           // key length 256 bits
  buf[11] = 3;          // NTS-KE attempts
  put_u32(buf + 12, 3600);
  buf[17] = 8;   // cookies
  buf[19] = 100; // cookie length
  buf[21] = 1;   // NAK

  chrony_auth_data_t got = {0};
  CHECK_ZERO(chrony_parse_auth_data(buf, 24, &got));
  EXPECT_EQ_INT(2, got.mode);
  EXPECT_EQ_INT(15, got.key_type);
  EXPECT_EQ_INT(42, got.key_id);
  EXPECT_EQ_INT(256, got.key_length);
  EXPECT_EQ_INT(3, got.ke_attempts);
  EXPECT_EQ_INT(3600, got.last_ke_ago);
  EXPECT_EQ_INT(8, got.cookies);
  EXPECT_EQ_INT(100, got.cookie_length);
  EXPECT_EQ_INT(1, got.nak);

  EXPECT_EQ_INT(CHRONY_RC_FAIL, chrony_parse_auth_data(buf, 21, &got));
  return 0;
}

DEF_TEST(names) {
  EXPECT_EQ_STR("normal", chrony_leap_status_name(0));
  EXPECT_EQ_STR("insert", chrony_leap_status_name(1));
  EXPECT_EQ_STR("delete", chrony_leap_status_name(2));
  EXPECT_EQ_STR("unsynchronised", chrony_leap_status_name(3));
  EXPECT_EQ_STR(NULL, chrony_leap_status_name(4));

  EXPECT_EQ_STR("none", chrony_auth_mode_name(0));
  EXPECT_EQ_STR("symmetric", chrony_auth_mode_name(1));
  EXPECT_EQ_STR("nts", chrony_auth_mode_name(2));
  EXPECT_EQ_STR("unknown", chrony_auth_mode_name(9));
  return 0;
}

int main(void) {
  RUN_TEST(config_socket_and_host);
  RUN_TEST(parse_server_stats);
  RUN_TEST(parse_clients);
  RUN_TEST(clients_add);
  RUN_TEST(clients_done);
  RUN_TEST(parse_ntp_data);
  RUN_TEST(parse_auth_data);
  RUN_TEST(names);

  END_TEST;
}
