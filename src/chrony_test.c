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

DEF_TEST(config_socket_and_host) {
  /* Socket first, then Host or Port: the configuration check fails, thus
   * "collectd -t" shows the conflict. */
  CHECK_ZERO(chrony_config("Socket", "/run/chrony/chronyd.sock"));
  EXPECT_EQ_INT(CHRONY_RC_OK, chrony_init());
  EXPECT_EQ_INT(CHRONY_RC_FAIL, chrony_config("Host", "localhost"));
  EXPECT_EQ_INT(CHRONY_RC_FAIL, chrony_config("Port", "323"));
  chrony_shutdown();
  EXPECT_EQ_PTR(NULL, g_chrony_socket_path);
  EXPECT_EQ_PTR(NULL, g_chrony_host);
  EXPECT_EQ_PTR(NULL, g_chrony_port);

  /* Host first, then Socket. */
  CHECK_ZERO(chrony_config("Host", "localhost"));
  EXPECT_EQ_INT(CHRONY_RC_FAIL,
                chrony_config("Socket", "/run/chrony/chronyd.sock"));
  EXPECT_EQ_PTR(NULL, g_chrony_socket_path);
  chrony_shutdown();
  EXPECT_EQ_PTR(NULL, g_chrony_host);
  return 0;
}

DEF_TEST(config_socket_relative) {
  /* chronyd resolves the reply address in its own working directory. Thus
   * a relative path is a configuration error. */
  EXPECT_EQ_INT(CHRONY_RC_FAIL, chrony_config("Socket", "chronyd.sock"));
  EXPECT_EQ_PTR(NULL, g_chrony_socket_path);
  EXPECT_EQ_INT(CHRONY_RC_FAIL, chrony_config("Socket", ""));
  EXPECT_EQ_PTR(NULL, g_chrony_socket_path);
  chrony_shutdown();
  return 0;
}

DEF_TEST(local_socket_owner) {
  char dir[] = "/tmp/chrony_test.XXXXXX";
  CHECK_NOT_NULL(mkdtemp(dir));

  int fd1 = chrony_bind_local(dir);
  OK(fd1 >= 0);
  char path1[sizeof(g_chrony_local.path)];
  sstrncpy(path1, g_chrony_local.path, sizeof(path1));
  struct stat st;
  CHECK_ZERO(stat(path1, &st));
  OK(S_ISSOCK(st.st_mode));

  /* A second bind in the same process must not take the first address. */
  struct chrony_local_s first = g_chrony_local;
  int fd2 = chrony_bind_local(dir);
  OK(fd2 >= 0);
  OK(strcmp(path1, g_chrony_local.path) != 0);
  CHECK_ZERO(stat(path1, &st));
  OK(S_ISSOCK(st.st_mode));

  /* chrony_remove_local removes only the address that it owns. */
  chrony_remove_local();
  CHECK_ZERO(stat(path1, &st));

  /* Another process replaced our file: do not remove it. */
  g_chrony_local = first;
  CHECK_ZERO(unlink(path1));
  int other = open(path1, O_CREAT | O_WRONLY, 0600);
  OK(other >= 0);
  close(other);
  chrony_remove_local();
  CHECK_ZERO(stat(path1, &st));
  OK(S_ISREG(st.st_mode));
  EXPECT_EQ_STR("", g_chrony_local.path);

  close(fd1);
  close(fd2);
  CHECK_ZERO(unlink(path1));
  CHECK_ZERO(rmdir(dir));
  return 0;
}

DEF_TEST(send_timeout) {
  /* A send must not block for ever when chronyd does not read its socket. */
  int sv[2];
  CHECK_ZERO(socketpair(AF_UNIX, SOCK_DGRAM, 0, sv));
  g_chrony_socket = sv[0];
  g_chrony_timeout = 3;
  EXPECT_EQ_INT(CHRONY_RC_OK, chrony_set_timeout());
  struct timeval tv = {0};
  socklen_t len = sizeof(tv);
  CHECK_ZERO(getsockopt(sv[0], SOL_SOCKET, SO_SNDTIMEO, &tv, &len));
  EXPECT_EQ_INT(3, (int)tv.tv_sec);
  close(sv[0]);
  close(sv[1]);
  g_chrony_socket = -1;
  g_chrony_timeout = -1;
  return 0;
}

int main(void) {
  RUN_TEST(config_socket_and_host);
  RUN_TEST(config_socket_relative);
  RUN_TEST(local_socket_owner);
  RUN_TEST(send_timeout);

  END_TEST;
}
