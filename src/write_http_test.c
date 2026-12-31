/**
 * collectd - src/write_http_test.c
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

#include "write_http.c" /* sic */

#include "testing.h"

DEF_TEST(flush_drops_unformattable_metrics) {
  wh_callback_t cb = {.format = WH_FORMAT_OTLP_JSON};
  pthread_mutex_init(&cb.send_buffer_lock, NULL);

  /* Untyped metrics cannot be represented in OTLP. */
  metric_family_t fam = {
      .name = "test",
      .type = METRIC_TYPE_UNTYPED,
  };
  CHECK_ZERO(metric_family_append(&fam, NULL, NULL, (value_t){0}, NULL));
  CHECK_ZERO(resource_metrics_add(&cb.resource_metrics, &fam));

  pthread_mutex_lock(&cb.send_buffer_lock);
  EXPECT_EQ_INT(EINVAL, flush_resource_metrics(&cb));

  /* The next flush must not fail because of the same metrics. */
  EXPECT_EQ_INT(0, cb.resource_metrics.num);

  resource_metrics_reset(&cb.resource_metrics);
  metric_family_metric_reset(&fam);
  pthread_mutex_destroy(&cb.send_buffer_lock);
  return 0;
}

int main(void) {
  RUN_TEST(flush_drops_unformattable_metrics);

  END_TEST;
}
