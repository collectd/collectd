/**
 * collectd - src/connectivity_test.c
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

#include "collectd.h"

#include "connectivity.c" /* sic */
#include "testing.h"

DEF_TEST(gen_message_payload) {
  struct {
    int state;
    int old_state;
    char const *interface;
    char const *want;
  } cases[] = {
      {LINK_STATE_DOWN, LINK_STATE_UP, "eth0",
       "{\"domain\":\"stateChange\",\"eventId\":1,\"eventName\":"
       "\"interface eth0 down\",\"lastEpochMicrosec\":1592987324125000,"
       "\"priority\":\"high\",\"reportingEntityName\":"
       "\"collectd connectivity plugin\",\"sequence\":0,\"sourceName\":"
       "\"eth0\",\"startEpochMicrosec\":1000000000000000,\"version\":1.0,"
       "\"stateChangeFields\":{\"newState\":\"outOfService\",\"oldState\":"
       "\"inService\",\"stateChangeFieldsVersion\":1.0,\"stateInterface\":"
       "\"eth0\"}}"},
      {LINK_STATE_UP, LINK_STATE_DOWN, "a\"b\\c",
       "{\"domain\":\"stateChange\",\"eventId\":2,\"eventName\":"
       "\"interface a\\\"b\\\\c up\",\"lastEpochMicrosec\":1592987324125000,"
       "\"priority\":\"high\",\"reportingEntityName\":"
       "\"collectd connectivity plugin\",\"sequence\":0,\"sourceName\":"
       "\"a\\\"b\\\\c\",\"startEpochMicrosec\":1000000000000000,\"version\":"
       "1.0,\"stateChangeFields\":{\"newState\":\"inService\",\"oldState\":"
       "\"outOfService\",\"stateChangeFieldsVersion\":1.0,"
       "\"stateInterface\":\"a\\\"b\\\\c\"}}"},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    char *got = NULL;
    CHECK_ZERO(gen_message_payload(cases[i].state, cases[i].old_state,
                                   cases[i].interface,
                                   TIME_T_TO_CDTIME_T(1000000000), &got));
    EXPECT_EQ_STR(cases[i].want, got);
    sfree(got);
  }

  return 0;
}

int main(void) {
  extern cdtime_t cdtime_mock;
  cdtime_mock = MS_TO_CDTIME_T(1592987324125);

  RUN_TEST(gen_message_payload);

  END_TEST;
}
