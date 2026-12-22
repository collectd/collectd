/**
 * collectd - src/sensors_test.c
 * MIT License
 *
 * Copyright (C) 2026  Florian octo Forster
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

#include "sensors.c"
#include "testing.h"

DEF_TEST(sensors_append) {
  struct {
    int feature_type;
    char const *feature;
    char const *label;
    double value;
    int want_fam;
    double want_value;
    char const *want_id;
    char const *want_type;
  } cases[] = {
      {SENSORS_FEATURE_IN, "in0", NULL, 1.2, FAM_VOLTAGE, 1.2, "chip-0/in0",
       "voltage"},
      {SENSORS_FEATURE_CURR, "curr1", NULL, 0.5, FAM_CURRENT, 0.5,
       "chip-0/curr1", "current"},
      {SENSORS_FEATURE_FAN, "fan1", NULL, 1200, FAM_FAN_SPEED, 1200,
       "chip-0/fan1", "fan"},
      {SENSORS_FEATURE_TEMP, "temp1", "Core 0", 42, FAM_TEMPERATURE, 42,
       "chip-0/temp1", "temperature"},
      {SENSORS_FEATURE_POWER, "power1", NULL, 15, FAM_POWER, 15,
       "chip-0/power1", "power"},
      {SENSORS_FEATURE_HUMIDITY, "humidity1", NULL, 45, FAM_HUMIDITY, 0.45,
       "chip-0/humidity1", "humidity"},
      {SENSORS_FEATURE_INTRUSION, "intrusion0", NULL, 1, -1, 0, NULL, NULL},
      /* ignored, see below */
      {SENSORS_FEATURE_FAN, "fan2", NULL, 900, -1, 0, NULL, NULL},
      {SENSORS_FEATURE_TEMP, "temp2", "Core 1", 43, -1, 0, NULL, NULL},
  };

  ignorelist_t *il = ignorelist_create(/* invert = */ 0);
  CHECK_NOT_NULL(il);
  CHECK_ZERO(ignorelist_add(il, "chip-0/fanspeed-fan2"));
  CHECK_ZERO(ignorelist_add(il, "chip-0/temperature-Core 1"));

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("# case %zu: %s\n", i, cases[i].feature);

    metric_family_t fams[FAM_MAX];
    memcpy(fams, fams_template, sizeof(fams));

    sensors_append(fams, cases[i].feature_type, "chip-0", cases[i].feature,
                   cases[i].label, cases[i].value, il);

    for (int f = 0; f < FAM_MAX; f++)
      EXPECT_EQ_INT((f == cases[i].want_fam) ? 1 : 0, (int)fams[f].metric.num);

    if (cases[i].want_fam >= 0) {
      metric_t const *m = fams[cases[i].want_fam].metric.ptr;
      EXPECT_EQ_DOUBLE(cases[i].want_value, m->value.gauge);
      EXPECT_EQ_STR(cases[i].want_id, metric_label_get(m, "hw.id"));
      EXPECT_EQ_STR(cases[i].feature, metric_label_get(m, "hw.name"));
      EXPECT_EQ_STR("chip-0", metric_label_get(m, "hw.parent"));
      EXPECT_EQ_STR(cases[i].label, metric_label_get(m, "hw.sensor_location"));
      EXPECT_EQ_STR(cases[i].want_type, metric_label_get(m, "hw.type"));
      metric_family_metric_reset(&fams[cases[i].want_fam]);
    }
  }

  ignorelist_free(il);
  return 0;
}

int main(void) {
  RUN_TEST(sensors_append);

  END_TEST;
}
