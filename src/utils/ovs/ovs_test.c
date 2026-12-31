/**
 * collectd - src/utils/ovs/ovs_test.c
 * Copyright (C) 2026       Bernd Zeimetz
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
 **/

#include "ovs.c" /* sic */
#include "testing.h"

/* These tests send messages over a socket pair instead of a connection to an
 * OVS DB server. "make check" runs them with valgrind, which reports memory
 * that is not freed after sending a message. */

static int test_connect(ovs_db_t *pdb, int *server) {
  int fds[2];
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0)
    return -1;

  *pdb = (ovs_db_t){.sock = fds[0]};
  pthread_mutex_init(&pdb->mutex, NULL);
  pthread_mutex_init(&pdb->sock_mutex, NULL);
  *server = fds[1];
  return 0;
}

static void test_disconnect(ovs_db_t *pdb, int server) {
  ovs_db_callback_remove_all(pdb);
  ovs_db_sock_close(pdb);
  close(server);
  pthread_mutex_destroy(&pdb->sock_mutex);
  pthread_mutex_destroy(&pdb->mutex);
}

/* Receive the message that has been sent to the server. */
static char const *test_receive(int server, char *buffer, size_t buffer_size) {
  ssize_t len = recv(server, buffer, buffer_size - 1, MSG_DONTWAIT);
  buffer[(len > 0) ? len : 0] = '\0';
  return buffer;
}

static void test_table_cb(__attribute__((unused)) yajl_val jupdates) {}

DEF_TEST(echo_reply) {
  ovs_db_t db;
  int server;
  CHECK_ZERO(test_connect(&db, &server));

  char const request[] = "{\"id\":\"echo\",\"method\":\"echo\",\"params\":[]}";
  CHECK_ZERO(ovs_db_json_data_process(&db, request, strlen(request)));

  char buffer[1024];
  EXPECT_EQ_STR("{\"result\":[],\"error\":null,\"id\":\"echo\"}",
                test_receive(server, buffer, sizeof(buffer)));

  test_disconnect(&db, server);
  return 0;
}

DEF_TEST(send_request) {
  ovs_db_t db;
  int server;
  CHECK_ZERO(test_connect(&db, &server));

  ovs_uid = 0x2a;
  CHECK_ZERO(ovs_db_send_request(&db, "transact", "[\"Open_vSwitch\"]", NULL));

  char buffer[1024];
  EXPECT_EQ_STR("{\"method\":\"transact\",\"params\":[\"Open_vSwitch\"],"
                "\"id\":\"2B\"}",
                test_receive(server, buffer, sizeof(buffer)));

  /* The parameters must be valid JSON. */
  OK(ovs_db_send_request(&db, "transact", "[", NULL) != 0);
  EXPECT_EQ_STR("", test_receive(server, buffer, sizeof(buffer)));

  test_disconnect(&db, server);
  return 0;
}

DEF_TEST(table_cb_register) {
  ovs_db_t db;
  int server;
  CHECK_ZERO(test_connect(&db, &server));

  ovs_uid = 0x2a;
  char const *columns[] = {"name", NULL};
  CHECK_ZERO(ovs_db_table_cb_register(&db, "Bridge", columns, test_table_cb,
                                      NULL, OVS_DB_TABLE_CB_FLAG_INITIAL));

  char buffer[1024];
  EXPECT_EQ_STR(
      "{\"method\":\"monitor\",\"params\":[\"Open_vSwitch\",\"2B\","
      "{\"Bridge\":[{\"columns\":[\"name\"],\"select\":{\"initial\":true,"
      "\"insert\":false,\"delete\":false,\"modify\":false}}]}],\"id\":\"2C\"}",
      test_receive(server, buffer, sizeof(buffer)));

  test_disconnect(&db, server);
  return 0;
}

int main(void) {
  RUN_TEST(echo_reply);
  RUN_TEST(send_request);
  RUN_TEST(table_cb_register);

  END_TEST;
}
