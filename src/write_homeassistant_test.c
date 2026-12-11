/**
 * collectd - src/write_homeassistant_test.c
 * Copyright © 2026 David Woodhouse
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
 *   David Woodhouse <dwmw2 at infradead.org>
 **/

#include "testing.h"
#include "write_homeassistant.c"

static wha_metric_t test_metrics[] = {
    {.name = "collectd_connectivity_interface_status",
     .device_class = "connectivity",
     .binary = true,
     .id_format = "connectivity_%{interface}",
     .entity_name_format = "%{interface}"},
    {.name = "custom_co2", .unit = "ppm", .device_class = "carbon_dioxide"},
    {.name = "custom_flag", .binary = true},
    {.name = "custom_rounded",
     .has_accuracy_decimals = true,
     .accuracy_decimals = 1},
};

static wha_conf_t test_conf = {
    .topic_prefix = "collectd",
    .discovery_prefix = "homeassistant",
    .availability_topic = "collectd/example.com/status",
    .store_rates = true,
    .metrics = test_metrics,
    .metrics_num = STATIC_ARRAY_SIZE(test_metrics),
};

static label_pair_t res_host[] = {
    {"host.name", "host.example.com"},
};

static label_pair_t lbl_temp[] = {
    {"chip", "coretemp-isa-0000"},
    {"sensor", "temp1"},
};

static metric_family_t fam_temp = {
    .name = "collectd_sensors_temperature",
    .unit = "Cel",
    .type = METRIC_TYPE_GAUGE,
    .resource = {.ptr = res_host, .num = STATIC_ARRAY_SIZE(res_host)},
};

static metric_t m_temp = {
    .family = &fam_temp,
    .label = {.ptr = lbl_temp, .num = STATIC_ARRAY_SIZE(lbl_temp)},
    .value = {.gauge = 42.5},
    .interval = TIME_T_TO_CDTIME_T(10),
};

static label_pair_t lbl_if[] = {
    {"interface", "eth+0#\"x\""},
};

static metric_family_t fam_if = {
    .name = "collectd_interface_rx_bytes_total",
    .unit = "By",
    .type = METRIC_TYPE_COUNTER,
    .resource = {.ptr = res_host, .num = STATIC_ARRAY_SIZE(res_host)},
};

static metric_t m_if = {
    .family = &fam_if,
    .label = {.ptr = lbl_if, .num = STATIC_ARRAY_SIZE(lbl_if)},
    .value = {.counter = 123456},
    .interval = TIME_T_TO_CDTIME_T(10),
};

static label_pair_t lbl_link[] = {
    {"interface", "eth0"},
};

static metric_family_t fam_link = {
    .name = "collectd_connectivity_interface_status",
    .type = METRIC_TYPE_GAUGE,
    .resource = {.ptr = res_host, .num = STATIC_ARRAY_SIZE(res_host)},
};

static metric_t m_link = {
    .family = &fam_link,
    .label = {.ptr = lbl_link, .num = STATIC_ARRAY_SIZE(lbl_link)},
    .value = {.gauge = 1},
    .interval = TIME_T_TO_CDTIME_T(10),
};

static metric_family_t fam_used = {
    .name = "system.memory.usage",
    .unit = "By",
    .type = METRIC_TYPE_UP_DOWN,
    .resource = {.ptr = res_host, .num = STATIC_ARRAY_SIZE(res_host)},
};

static metric_t m_used = {
    .family = &fam_used,
    .value = {.up_down = 4096},
    .interval = TIME_T_TO_CDTIME_T(10),
};

static metric_family_t fam_rounded = {
    .name = "custom_rounded",
    .type = METRIC_TYPE_GAUGE,
    .resource = {.ptr = res_host, .num = STATIC_ARRAY_SIZE(res_host)},
};

static metric_t m_rounded = {
    .family = &fam_rounded,
    .value = {.gauge = 136.425},
    .interval = TIME_T_TO_CDTIME_T(10),
};

DEF_TEST(state_topic) {
  strbuf_t buf = STRBUF_CREATE;

  CHECK_ZERO(wha_format_state_topic(&buf, &test_conf, &m_temp));
  EXPECT_EQ_STR("collectd/host.example.com/collectd_sensors_temperature/"
                "coretemp-isa-0000/temp1",
                buf.ptr);

  /* Wildcards are replaced in topics. */
  strbuf_reset(&buf);
  CHECK_ZERO(wha_format_state_topic(&buf, &test_conf, &m_if));
  EXPECT_EQ_STR(
      "collectd/host.example.com/collectd_interface_rx_bytes_total/eth_0_\"x\"",
      buf.ptr);

  STRBUF_DESTROY(buf);
  return 0;
}

DEF_TEST(discovery_topic) {
  strbuf_t buf = STRBUF_CREATE;

  CHECK_ZERO(wha_format_discovery_topic(&buf, &test_conf, &m_temp));
  EXPECT_EQ_STR("homeassistant/sensor/host_example_com/"
                "collectd_sensors_temperature_coretemp-isa-0000_temp1/config",
                buf.ptr);

  strbuf_reset(&buf);
  CHECK_ZERO(wha_format_discovery_topic(&buf, &test_conf, &m_if));
  EXPECT_EQ_STR("homeassistant/sensor/host_example_com/"
                "collectd_interface_rx_bytes_total_eth_0__x_/config",
                buf.ptr);

  /* Custom IDFormat on connectivity: "connectivity_%{interface}" ->
   * "connectivity_eth0" */
  strbuf_reset(&buf);
  CHECK_ZERO(wha_format_discovery_topic(&buf, &test_conf, &m_link));
  EXPECT_EQ_STR("homeassistant/binary_sensor/host_example_com/"
                "connectivity_eth0/config",
                buf.ptr);

  STRBUF_DESTROY(buf);
  return 0;
}

/* Unique IDs must never change, see wha_format_unique_id(). If this test
 * fails, existing users lose their entities' customizations and history. */
DEF_TEST(unique_id) {
  strbuf_t buf = STRBUF_CREATE;

  CHECK_ZERO(wha_format_unique_id(&buf, &test_conf, &m_temp));
  EXPECT_EQ_STR("collectd_host_example_com_"
                "collectd_sensors_temperature_coretemp-isa-0000_temp1",
                buf.ptr);

  strbuf_reset(&buf);
  CHECK_ZERO(wha_format_unique_id(&buf, &test_conf, &m_if));
  EXPECT_EQ_STR("collectd_host_example_com_"
                "collectd_interface_rx_bytes_total_eth_0__x_",
                buf.ptr);

  STRBUF_DESTROY(buf);
  return 0;
}

/* Device IDs must never change, see wha_format_device_id(). */
DEF_TEST(device_id) {
  strbuf_t buf = STRBUF_CREATE;

  CHECK_ZERO(wha_format_device_id(&buf, &m_temp));
  EXPECT_EQ_STR("collectd_host_example_com", buf.ptr);

  STRBUF_DESTROY(buf);
  return 0;
}

DEF_TEST(discovery_payload) {
  strbuf_t buf = STRBUF_CREATE;

  CHECK_ZERO(wha_format_discovery(&buf, &test_conf, &m_temp));
  EXPECT_EQ_STR(
      "{\"name\":\"collectd_sensors_temperature coretemp-isa-0000 temp1\","
      "\"unique_id\":\"collectd_host_example_com_"
      "collectd_sensors_temperature_coretemp-isa-0000_temp1\","
      "\"state_topic\":\"collectd/host.example.com/"
      "collectd_sensors_temperature/coretemp-isa-0000/temp1\","
      "\"availability_topic\":\"collectd/example.com/status\","
      "\"state_class\":\"measurement\","
      "\"unit_of_measurement\":\"Cel\","
      "\"expire_after\":20,"
      "\"device\":{\"identifiers\":[\"collectd_host_example_com\"],"
      "\"name\":\"host.example.com\",\"model\":\"collectd\"},"
      "\"origin\":{\"name\":\"collectd\",\"sw_version\":\"" PACKAGE_VERSION
      "\",\"support_url\":\"https://collectd.org/\"}}",
      buf.ptr);

  /* Raw counter (StoreRates false) uses total_increasing. */
  wha_conf_t raw_conf = test_conf;
  raw_conf.store_rates = false;
  strbuf_reset(&buf);
  CHECK_ZERO(wha_format_discovery(&buf, &raw_conf, &m_if));
  EXPECT_EQ_STR(
      "{\"name\":\"collectd_interface_rx_bytes_total eth+0#\\\"x\\\"\","
      "\"unique_id\":\"collectd_host_example_com_"
      "collectd_interface_rx_bytes_total_eth_0__x_\","
      "\"state_topic\":\"collectd/host.example.com/"
      "collectd_interface_rx_bytes_total/eth_0_\\\"x\\\"\","
      "\"availability_topic\":\"collectd/example.com/status\","
      "\"state_class\":\"total_increasing\","
      "\"unit_of_measurement\":\"By\","
      "\"expire_after\":20,"
      "\"device\":{\"identifiers\":[\"collectd_host_example_com\"],"
      "\"name\":\"host.example.com\",\"model\":\"collectd\"},"
      "\"origin\":{\"name\":\"collectd\",\"sw_version\":\"" PACKAGE_VERSION
      "\",\"support_url\":\"https://collectd.org/\"}}",
      buf.ptr);

  /* A counter converted to a rate gets a per-second unit. */
  strbuf_reset(&buf);
  CHECK_ZERO(wha_format_discovery(&buf, &test_conf, &m_if));
  OK(strstr(buf.ptr, "\"state_class\":\"measurement\"") != NULL);
  OK(strstr(buf.ptr, "\"unit_of_measurement\":\"By/s\"") != NULL);

  /* Up-down counters are not converted to a rate and keep their unit. */
  strbuf_reset(&buf);
  CHECK_ZERO(wha_format_discovery(&buf, &test_conf, &m_used));
  OK(strstr(buf.ptr, "\"unit_of_measurement\":\"By\"") != NULL);

  /* Connectivity binary sensor with custom name and ID format. */
  strbuf_reset(&buf);
  CHECK_ZERO(wha_format_discovery(&buf, &test_conf, &m_link));
  EXPECT_EQ_STR(
      "{\"name\":\"eth0\","
      "\"unique_id\":\"collectd_host_example_com_"
      "connectivity_eth0\","
      "\"state_topic\":\"collectd/host.example.com/"
      "collectd_connectivity_interface_status/eth0\","
      "\"availability_topic\":\"collectd/example.com/status\","
      "\"payload_on\":\"1\",\"payload_off\":\"0\","
      "\"device_class\":\"connectivity\","
      "\"expire_after\":20,"
      "\"device\":{\"identifiers\":[\"collectd_host_example_com\"],"
      "\"name\":\"host.example.com\",\"model\":\"collectd\"},"
      "\"origin\":{\"name\":\"collectd\",\"sw_version\":\"" PACKAGE_VERSION
      "\",\"support_url\":\"https://collectd.org/\"}}",
      buf.ptr);

  /* AccuracyDecimals produces suggested_display_precision. */
  strbuf_reset(&buf);
  CHECK_ZERO(wha_format_discovery(&buf, &test_conf, &m_rounded));
  OK(strstr(buf.ptr, "\"suggested_display_precision\":1") != NULL);

  STRBUF_DESTROY(buf);
  return 0;
}

DEF_TEST(format_value) {
  strbuf_t buf = STRBUF_CREATE;

  CHECK_ZERO(wha_format_value(&buf, &test_conf, &m_temp));
  EXPECT_EQ_STR("42.5", buf.ptr);

  strbuf_reset(&buf);
  CHECK_ZERO(wha_format_value(&buf, &test_conf, &m_link));
  EXPECT_EQ_STR("1", buf.ptr);

  /* AccuracyDecimals rounds and drops trailing zeros. */
  strbuf_reset(&buf);
  CHECK_ZERO(wha_format_value(&buf, &test_conf, &m_rounded));
  EXPECT_EQ_STR("136.4", buf.ptr);

  wha_conf_t raw_conf = test_conf;
  raw_conf.store_rates = false;
  strbuf_reset(&buf);
  CHECK_ZERO(wha_format_value(&buf, &raw_conf, &m_if));
  EXPECT_EQ_STR("123456", buf.ptr);

  STRBUF_DESTROY(buf);
  return 0;
}

DEF_TEST(lookup_metric) {
  EXPECT_EQ_PTR((void *)(test_metrics + 0),
                (void *)wha_lookup_metric(&test_conf, &fam_link));
  EXPECT_EQ_PTR(NULL, (void *)wha_lookup_metric(&test_conf, &fam_temp));
  return 0;
}

int main(void) {
  RUN_TEST(state_topic);
  RUN_TEST(discovery_topic);
  RUN_TEST(unique_id);
  RUN_TEST(device_id);
  RUN_TEST(discovery_payload);
  RUN_TEST(format_value);
  RUN_TEST(lookup_metric);

  END_TEST;
}
