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
  CHECK_ZERO(chrony_config("Socket", "/run/chrony/chronyd.sock"));
  EXPECT_EQ_INT(CHRONY_RC_OK, chrony_init());

  CHECK_ZERO(chrony_config("Host", "localhost"));
  EXPECT_EQ_INT(CHRONY_RC_FAIL, chrony_init());

  chrony_shutdown();
  EXPECT_EQ_PTR(NULL, g_chrony_socket_path);
  EXPECT_EQ_PTR(NULL, g_chrony_host);
  return 0;
}

int main(void) {
  RUN_TEST(config_socket_and_host);

  END_TEST;
}
