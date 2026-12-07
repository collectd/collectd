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

#include "write_homeassistant.c"

#include "testing.h"

static wha_type_t user_types[] = {
    {"gauge", "ppm", "carbon_dioxide"},
    {"if_octets", "B", "data_size"},
};

static wha_conf_t conf = {
    .topic_prefix = "collectd",
    .discovery_prefix = "homeassistant",
    .availability_topic = "collectd/example.com/status",
    .store_rates = true,
    .types = user_types,
    .types_num = STATIC_ARRAY_SIZE(user_types),
};

static data_source_t dsrc_gauge[] = {{"value", DS_TYPE_GAUGE, NAN, NAN}};
static data_set_t ds_temperature = {"temperature", 1, dsrc_gauge};
static data_set_t ds_memory = {"memory", 1, dsrc_gauge};

static data_source_t dsrc_if_octets[] = {{"rx", DS_TYPE_DERIVE, 0, NAN},
                                         {"tx", DS_TYPE_DERIVE, 0, NAN}};
static data_set_t ds_if_octets = {"if_octets", 2, dsrc_if_octets};

static value_list_t vl_temperature = {
    .values = &(value_t){.gauge = 21.5},
    .values_len = 1,
    .interval = TIME_T_TO_CDTIME_T_STATIC(10),
    .host = "host.example.com",
    .plugin = "sensors",
    .plugin_instance = "coretemp-isa-0000",
    .type = "temperature",
    .type_instance = "temp1",
};

static value_list_t vl_memory = {
    .values = &(value_t){.gauge = 1024},
    .values_len = 1,
    .interval = TIME_T_TO_CDTIME_T_STATIC(10),
    .host = "host.example.com",
    .plugin = "memory",
    .type = "memory",
    .type_instance = "used",
};

static value_list_t vl_if_octets = {
    .values = (value_t[]){{.derive = 1000}, {.derive = 2000}},
    .values_len = 2,
    .interval = TIME_T_TO_CDTIME_T_STATIC(10),
    .host = "host.example.com",
    .plugin = "interface",
    .plugin_instance = "eth+0#\"x\"",
    .type = "if_octets",
};

DEF_TEST(state_topic) {
  char buf[WHA_TOPIC_SIZE];

  CHECK_ZERO(wha_format_state_topic(buf, sizeof(buf), &conf, &ds_temperature,
                                    &vl_temperature, 0));
  EXPECT_EQ_STR("collectd/host.example.com/sensors-coretemp-isa-0000/"
                "temperature-temp1",
                buf);

  /* The data source is appended and wildcards are replaced. */
  CHECK_ZERO(wha_format_state_topic(buf, sizeof(buf), &conf, &ds_if_octets,
                                    &vl_if_octets, 1));
  EXPECT_EQ_STR("collectd/host.example.com/interface-eth_0_\"x\"/if_octets/tx",
                buf);

  wha_conf_t no_prefix = conf;
  no_prefix.topic_prefix = "";
  CHECK_ZERO(wha_format_state_topic(buf, sizeof(buf), &no_prefix, &ds_memory,
                                    &vl_memory, 0));
  EXPECT_EQ_STR("host.example.com/memory/memory-used", buf);

  EXPECT_EQ_INT(ENOBUFS, wha_format_state_topic(buf, 16, &conf, &ds_memory,
                                                &vl_memory, 0));

  return 0;
}

DEF_TEST(discovery_topic) {
  char buf[WHA_TOPIC_SIZE];

  CHECK_ZERO(wha_format_discovery_topic(buf, sizeof(buf), &conf,
                                        &ds_temperature, &vl_temperature, 0));
  EXPECT_EQ_STR("homeassistant/sensor/host_example_com/"
                "sensors_coretemp-isa-0000_temperature_temp1/config",
                buf);

  CHECK_ZERO(wha_format_discovery_topic(buf, sizeof(buf), &conf, &ds_if_octets,
                                        &vl_if_octets, 0));
  EXPECT_EQ_STR("homeassistant/sensor/host_example_com/"
                "interface_eth_0__x__if_octets_rx/config",
                buf);

  return 0;
}

DEF_TEST(discovery) {
  char buf[WHA_PAYLOAD_SIZE];

  /* Built-in unit and device class. */
  CHECK_ZERO(wha_format_discovery(buf, sizeof(buf), &conf, &ds_temperature,
                                  &vl_temperature, 0));
  EXPECT_EQ_STR("{\"name\":\"sensors-coretemp-isa-0000 temperature-temp1\","
                "\"unique_id\":\"collectd_host_example_com_"
                "sensors_coretemp-isa-0000_temperature_temp1\","
                "\"state_topic\":\"collectd/host.example.com/"
                "sensors-coretemp-isa-0000/temperature-temp1\","
                "\"availability_topic\":\"collectd/example.com/status\","
                "\"state_class\":\"measurement\","
                "\"unit_of_measurement\":\"°C\","
                "\"device_class\":\"temperature\","
                "\"expire_after\":20,"
                "\"device\":{\"identifiers\":[\"collectd_host_example_com\"],"
                "\"name\":\"host.example.com\",\"model\":\"" PACKAGE_NAME "\"},"
                "\"origin\":{\"name\":\"" PACKAGE_NAME
                "\",\"sw_version\":\"" PACKAGE_VERSION
                "\",\"support_url\":\"https://collectd.org/\"}}",
                buf);

  /* The type is left out of the name if it equals the plugin. */
  CHECK_ZERO(
      wha_format_discovery(buf, sizeof(buf), &conf, &ds_memory, &vl_memory, 0));
  OK(strstr(buf, "{\"name\":\"memory used\",") == buf);
  OK(strstr(buf,
            "\"unit_of_measurement\":\"B\",\"device_class\":\"data_size\"") !=
     NULL);

  /* Strings are escaped; a configured type takes precedence. */
  CHECK_ZERO(wha_format_discovery(buf, sizeof(buf), &conf, &ds_if_octets,
                                  &vl_if_octets, 1));
  OK(strstr(buf, "{\"name\":\"interface-eth+0#\\\"x\\\" if_octets tx\",") ==
     buf);
  OK(strstr(buf, "\"state_topic\":\"collectd/host.example.com/"
                 "interface-eth_0_\\\"x\\\"/if_octets/tx\",") != NULL);
  OK(strstr(buf, "\"state_class\":\"measurement\","
                 "\"unit_of_measurement\":\"B\","
                 "\"device_class\":\"data_size\","
                 "\"suggested_display_precision\":2,"
                 "\"expire_after\":20,") != NULL);

  /* Built-in units describe rates, so they don't apply to raw counters. */
  wha_conf_t no_types = conf;
  no_types.types_num = 0;
  wha_conf_t raw = no_types;
  raw.store_rates = false;
  CHECK_ZERO(wha_format_discovery(buf, sizeof(buf), &raw, &ds_if_octets,
                                  &vl_if_octets, 0));
  OK(strstr(buf, "\"state_class\":\"total\",\"expire_after\"") != NULL);

  /* Unlike a DERIVE, a COUNTER never decreases. */
  data_source_t dsrc_counter[] = {{"value", DS_TYPE_COUNTER, 0, NAN}};
  data_set_t ds_counter = {"counter", 1, dsrc_counter};
  value_list_t vl_counter = vl_memory;
  vl_counter.values = &(value_t){.counter = 42};
  sstrncpy(vl_counter.type, "counter", sizeof(vl_counter.type));
  CHECK_ZERO(wha_format_discovery(buf, sizeof(buf), &raw, &ds_counter,
                                  &vl_counter, 0));
  OK(strstr(buf, "\"state_class\":\"total_increasing\",\"expire_after\"") !=
     NULL);

  /* Rates of types without a device class have a unit as well. */
  data_set_t ds_if_packets = {"if_packets", 2, dsrc_if_octets};
  value_list_t vl_if_packets = vl_if_octets;
  sstrncpy(vl_if_packets.type, "if_packets", sizeof(vl_if_packets.type));
  CHECK_ZERO(wha_format_discovery(buf, sizeof(buf), &no_types, &ds_if_packets,
                                  &vl_if_packets, 0));
  OK(strstr(buf, "\"state_class\":\"measurement\","
                 "\"unit_of_measurement\":\"packets/s\","
                 "\"suggested_display_precision\":2,") != NULL);
  CHECK_ZERO(wha_format_discovery(buf, sizeof(buf), &no_types, &ds_if_octets,
                                  &vl_if_octets, 0));
  OK(strstr(buf, "\"unit_of_measurement\":\"B/s\","
                 "\"device_class\":\"data_rate\",") != NULL);

  EXPECT_EQ_INT(ENOBUFS, wha_format_discovery(buf, 128, &conf, &ds_memory,
                                              &vl_memory, 0));

  return 0;
}

DEF_TEST(lookup_type) {
  wha_conf_t no_types = conf;
  no_types.types_num = 0;

  struct {
    char const *plugin;
    char const *type;
    char const *type_instance;
    char const *unit;
    char const *device_class;
  } cases[] = {
      /* The charge of a battery is a percentage like any other, but for its
       * device class. */
      {"battery", "percent", "charged", "%", "battery"},
      {"battery", "percent", "degraded", "%", NULL},
      {"nut", "percent", "charge", "%", "battery"},
      {"nut", "percent", "load", "%", NULL},
      {"df", "percent", "charged", "%", NULL},
      /* Units which only one plugin is known to use. */
      {"nut", "timeleft", "battery", "s", "duration"},
      {"apcups", "timeleft", "", NULL, NULL},
      {"apcups", "charge", "", "%", "battery"},
      {"battery", "charge", "", NULL, NULL},
      {"barometer", "pressure", "", "hPa", "atmospheric_pressure"},
      {"sensors", "pressure", "", NULL, NULL},
      {"battery", "energy_wh", "", "Wh", "energy_storage"},
      {"ntpd", "delay", "example.com", "s", "duration"},
      {"netapp", "delay", "", NULL, NULL},
      /* Any plugin. */
      {"chrony", "time_offset", "", "s", "duration"},
      {"smart", "smart_temperature", "", "°C", "temperature"},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    value_list_t vl = {0};
    sstrncpy(vl.plugin, cases[i].plugin, sizeof(vl.plugin));
    sstrncpy(vl.type, cases[i].type, sizeof(vl.type));
    sstrncpy(vl.type_instance, cases[i].type_instance,
             sizeof(vl.type_instance));

    wha_type_t const *t =
        wha_lookup_type(&no_types, &vl, "value", WHA_STATE_CLASS_MEASUREMENT);
    printf("# %s/%s-%s\n", cases[i].plugin, cases[i].type,
           cases[i].type_instance);
    if (cases[i].unit == NULL) {
      OK(t == NULL);
      continue;
    }
    OK(t != NULL);
    EXPECT_EQ_STR(cases[i].unit, t->unit);
    if (cases[i].device_class == NULL)
      OK(t->device_class == NULL);
    else
      EXPECT_EQ_STR(cases[i].device_class, t->device_class);
  }

  /* A configured type applies whatever the plugin is. */
  value_list_t vl = {.plugin = "battery", .type = "gauge"};
  wha_type_t const *t =
      wha_lookup_type(&conf, &vl, "value", WHA_STATE_CLASS_MEASUREMENT);
  OK(t != NULL);
  EXPECT_EQ_STR("ppm", t->unit);

  return 0;
}

DEF_TEST(binary_sensor) {
  char buf[WHA_PAYLOAD_SIZE];

  /* The link state of the connectivity plugin. */
  data_set_t ds_gauge = {"gauge", 1, dsrc_gauge};
  value_list_t vl_link = {
      .values = &(value_t){.gauge = 1},
      .values_len = 1,
      .interval = TIME_T_TO_CDTIME_T_STATIC(10),
      .host = "host.example.com",
      .plugin = "connectivity",
      .plugin_instance = "eth0",
      .type = "gauge",
      .type_instance = "interface_status",
  };

  EXPECT_EQ_INT(WHA_KIND_BINARY,
                wha_entity_kind(&conf, &ds_gauge, &vl_link, 0));
  CHECK_ZERO(wha_format_discovery_topic(buf, sizeof(buf), &conf, &ds_gauge,
                                        &vl_link, 0));
  EXPECT_EQ_STR("homeassistant/binary_sensor/host_example_com/"
                "connectivity_eth0/config",
                buf);

  /* The unit configured for "gauge" does not apply. */
  CHECK_ZERO(
      wha_format_discovery(buf, sizeof(buf), &conf, &ds_gauge, &vl_link, 0));
  EXPECT_EQ_STR("{\"name\":\"eth0\","
                "\"unique_id\":\"collectd_host_example_com_connectivity_eth0\","
                "\"state_topic\":\"collectd/host.example.com/connectivity-eth0/"
                "gauge-interface_status\","
                "\"availability_topic\":\"collectd/example.com/status\","
                "\"payload_on\":\"1\",\"payload_off\":\"0\","
                "\"device_class\":\"connectivity\","
                "\"expire_after\":20,"
                "\"device\":{\"identifiers\":[\"collectd_host_example_com\"],"
                "\"name\":\"host.example.com\",\"model\":\"" PACKAGE_NAME "\"},"
                "\"origin\":{\"name\":\"" PACKAGE_NAME
                "\",\"sw_version\":\"" PACKAGE_VERSION
                "\",\"support_url\":\"https://collectd.org/\"}}",
                buf);

  /* Other gauges of that plugin, or of others, are ordinary sensors. */
  value_list_t vl_other = vl_link;
  sstrncpy(vl_other.plugin, "snmp", sizeof(vl_other.plugin));
  EXPECT_EQ_INT(WHA_KIND_SENSOR,
                wha_entity_kind(&conf, &ds_gauge, &vl_other, 0));
  CHECK_ZERO(wha_format_discovery_topic(buf, sizeof(buf), &conf, &ds_gauge,
                                        &vl_other, 0));
  EXPECT_EQ_STR("homeassistant/sensor/host_example_com/"
                "snmp_eth0_gauge_interface_status/config",
                buf);

  /* The "bool" type is binary without being configured. */
  data_set_t ds_bool = {"bool", 1, dsrc_gauge};
  value_list_t vl_bool = vl_memory;
  sstrncpy(vl_bool.plugin, "mysql", sizeof(vl_bool.plugin));
  sstrncpy(vl_bool.type, "bool", sizeof(vl_bool.type));
  sstrncpy(vl_bool.type_instance, "slave-sql-running",
           sizeof(vl_bool.type_instance));
  EXPECT_EQ_INT(WHA_KIND_BINARY, wha_entity_kind(&conf, &ds_bool, &vl_bool, 0));
  CHECK_ZERO(wha_format_discovery_topic(buf, sizeof(buf), &conf, &ds_bool,
                                        &vl_bool, 0));
  EXPECT_EQ_STR("homeassistant/binary_sensor/host_example_com/"
                "mysql_bool_slave-sql-running/config",
                buf);
  CHECK_ZERO(
      wha_format_discovery(buf, sizeof(buf), &conf, &ds_bool, &vl_bool, 0));
  OK(strstr(buf, "\"payload_on\":\"1\",\"payload_off\":\"0\","
                 "\"expire_after\":20,") != NULL);
  OK(strstr(buf, "state_class") == NULL);

  /* Other types are if configured so, with the device class given. */
  wha_type_t binary_types[] = {
      {"memory", "ignored", "problem", .binary = true},
  };
  wha_conf_t binary_conf = conf;
  binary_conf.types = binary_types;
  binary_conf.types_num = STATIC_ARRAY_SIZE(binary_types);
  EXPECT_EQ_INT(WHA_KIND_BINARY,
                wha_entity_kind(&binary_conf, &ds_memory, &vl_memory, 0));
  CHECK_ZERO(wha_format_discovery(buf, sizeof(buf), &binary_conf, &ds_memory,
                                  &vl_memory, 0));
  OK(strstr(buf, "\"payload_on\":\"1\",\"payload_off\":\"0\","
                 "\"device_class\":\"problem\",\"expire_after\"") != NULL);
  OK(strstr(buf, "unit_of_measurement") == NULL);

  /* Only gauges can be binary. */
  wha_type_t derive_types[] = {{"if_octets", NULL, NULL, .binary = true}};
  binary_conf.types = derive_types;
  EXPECT_EQ_INT(WHA_KIND_SENSOR,
                wha_entity_kind(&binary_conf, &ds_if_octets, &vl_if_octets, 0));

  return 0;
}

DEF_TEST(value) {
  char buf[64];
  wha_conf_t no_types = conf;
  no_types.types_num = 0;
  wha_conf_t raw = no_types;
  raw.store_rates = false;

  CHECK_ZERO(wha_format_value(buf, sizeof(buf), &conf, &ds_temperature,
                              &vl_temperature, 0, NULL));
  EXPECT_EQ_STR("21.5", buf);

  /* Raw counter. */
  CHECK_ZERO(wha_format_value(buf, sizeof(buf), &raw, &ds_if_octets,
                              &vl_if_octets, 1, NULL));
  EXPECT_EQ_STR("2000", buf);

  /* Rate; not available until there are two values. */
  gauge_t rates[] = {12.5, NAN};
  CHECK_ZERO(wha_format_value(buf, sizeof(buf), &no_types, &ds_if_octets,
                              &vl_if_octets, 0, rates));
  EXPECT_EQ_STR("12.5", buf);
  EXPECT_EQ_INT(ENOENT,
                wha_format_value(buf, sizeof(buf), &no_types, &ds_if_octets,
                                 &vl_if_octets, 1, rates));

  /* Rates are rounded to two decimals, without trailing zeros. */
  struct {
    gauge_t rate;
    char const *want;
  } cases[] = {
      {136.400599062019, "136.4"},
      {260953.392508364, "260953.39"},
      {3.0, "3"},
      {100.0, "100"},
      {0.0, "0"},
      {-0.001, "0"},
      {-2.5, "-2.5"},
      {0.005001, "0.01"},
      {1e18, "1e+18"},
  };
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    rates[0] = cases[i].rate;
    CHECK_ZERO(wha_format_value(buf, sizeof(buf), &no_types, &ds_if_octets,
                                &vl_if_octets, 0, rates));
    EXPECT_EQ_STR(cases[i].want, buf);
  }

  /* Gauges are published as they are, */
  value_list_t vl_noisy = vl_temperature;
  vl_noisy.values = &(value_t){.gauge = 21.4567};
  CHECK_ZERO(wha_format_value(buf, sizeof(buf), &conf, &ds_temperature,
                              &vl_noisy, 0, NULL));
  EXPECT_EQ_STR("21.4567", buf);

  /* unless the number of decimals is configured, for gauges and rates. */
  wha_type_t accuracy_types[] = {
      {"if_octets", "B/s", "data_rate", .has_accuracy_decimals = true,
       .accuracy_decimals = 0},
      {"temperature", "°C", "temperature", .has_accuracy_decimals = true,
       .accuracy_decimals = 1},
  };
  wha_conf_t accuracy = conf;
  accuracy.types = accuracy_types;
  accuracy.types_num = STATIC_ARRAY_SIZE(accuracy_types);
  CHECK_ZERO(wha_format_value(buf, sizeof(buf), &accuracy, &ds_temperature,
                              &vl_noisy, 0, NULL));
  EXPECT_EQ_STR("21.5", buf);
  rates[0] = 136.400599062019;
  CHECK_ZERO(wha_format_value(buf, sizeof(buf), &accuracy, &ds_if_octets,
                              &vl_if_octets, 0, rates));
  EXPECT_EQ_STR("136", buf);

  /* It is announced as the precision to display as well. */
  char payload[WHA_PAYLOAD_SIZE];
  CHECK_ZERO(wha_format_discovery(payload, sizeof(payload), &accuracy,
                                  &ds_temperature, &vl_noisy, 0));
  OK(strstr(payload, "\"suggested_display_precision\":1,") != NULL);
  CHECK_ZERO(wha_format_discovery(payload, sizeof(payload), &accuracy,
                                  &ds_if_octets, &vl_if_octets, 0));
  OK(strstr(payload, "\"suggested_display_precision\":0,") != NULL);
  CHECK_ZERO(wha_format_discovery(payload, sizeof(payload), &conf,
                                  &ds_temperature, &vl_noisy, 0));
  OK(strstr(payload, "suggested_display_precision") == NULL);

  /* It does not apply to raw counters. */
  accuracy.store_rates = false;
  CHECK_ZERO(wha_format_value(buf, sizeof(buf), &accuracy, &ds_if_octets,
                              &vl_if_octets, 1, NULL));
  EXPECT_EQ_STR("2000", buf);

  value_list_t vl_nan = vl_temperature;
  vl_nan.values = &(value_t){.gauge = NAN};
  EXPECT_EQ_INT(ENOENT, wha_format_value(buf, sizeof(buf), &conf,
                                         &ds_temperature, &vl_nan, 0, NULL));

  return 0;
}

DEF_TEST(state_class) {
  EXPECT_EQ_INT(WHA_STATE_CLASS_MEASUREMENT,
                wha_state_class(DS_TYPE_GAUGE, false));
  EXPECT_EQ_INT(WHA_STATE_CLASS_MEASUREMENT,
                wha_state_class(DS_TYPE_DERIVE, true));
  EXPECT_EQ_INT(WHA_STATE_CLASS_TOTAL, wha_state_class(DS_TYPE_DERIVE, false));
  EXPECT_EQ_INT(WHA_STATE_CLASS_TOTAL_INCREASING,
                wha_state_class(DS_TYPE_COUNTER, false));
  EXPECT_EQ_INT(WHA_STATE_CLASS_TOTAL_INCREASING,
                wha_state_class(DS_TYPE_ABSOLUTE, false));

  return 0;
}

/* wha_find_type() does a binary search. */
DEF_TEST(builtin_types_sorted) {
  for (size_t i = 1; i < STATIC_ARRAY_SIZE(wha_builtin_types); i++) {
    printf("# %s\n", wha_builtin_types[i].type);
    OK(wha_type_cmp(wha_builtin_types + i - 1, wha_builtin_types + i) < 0);
  }

  return 0;
}

/* What is not given in a <Type> block. */
DEF_TEST(resolve_types) {
  wha_type_t types[] = {
      {.type = strdup("percent"), .plugin = strdup("nut")},
      {.type = strdup("load"),
       .data_source = strdup("shortterm"),
       .name_format = strdup("Load (1 min)")},
      {.type = strdup("percent"),
       .plugin = strdup("nut"),
       .type_instance = strdup("charge"),
       .name_format = strdup("Battery")},
      {.type = strdup("load"),
       .has_accuracy_decimals = true,
       .accuracy_decimals = 1},
      {.type = strdup("percent"),
       .plugin = strdup("cpu"),
       .unit = strdup("percent"),
       .has_accuracy_decimals = true},
      {.type = strdup("percent"),
       .plugin = strdup("cpu"),
       .type_instance = strdup("idle"),
       .binary = true,
       .has_binary = true},
      {.type = strdup("pressure")},
  };
  wha_conf_t c = conf;
  c.types = types;
  c.types_num = STATIC_ARRAY_SIZE(types);
  CHECK_ZERO(wha_resolve_types(&c));

  struct {
    wha_type_t key;
    char const *unit;
    char const *device_class;
    char const *name_format;
    int accuracy_decimals;
    bool binary;
  } cases[] = {
      /* What is configured for all values of the type, */
      {{"load", .data_source = "shortterm"}, NULL, NULL, "Load (1 min)", 1},
      {{"load"}, NULL, NULL, NULL, 1},
      /* what is built in for all values of the type, */
      {{"percent", .plugin = "nut"}, "%", NULL, NULL, -1},
      /* or for just these values, */
      {{"percent", .plugin = "nut", .type_instance = "charge"},
       "%",
       "battery",
       "Battery",
       -1},
      /* or the closest block which is configured. */
      {{"percent", .plugin = "cpu"}, "percent", NULL, NULL, 0},
      {{"percent", .plugin = "cpu", .type_instance = "idle"},
       "percent",
       NULL,
       NULL,
       0,
       true},
      /* What is built in for only some of the values is not for all. */
      {{"pressure"}, NULL, NULL, NULL, -1},
  };
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    wha_type_t const *t =
        bsearch(&cases[i].key, types, STATIC_ARRAY_SIZE(types), sizeof(*types),
                wha_type_cmp);
    printf("# %zu: %s\n", i, cases[i].key.type);
    OK(t != NULL);
#define EXPECT_EQ_STR_NULL(want, got)                                          \
  do {                                                                         \
    if ((want) == NULL)                                                        \
      OK((got) == NULL);                                                       \
    else                                                                       \
      EXPECT_EQ_STR((want), (got));                                            \
  } while (0)
    EXPECT_EQ_STR_NULL(cases[i].unit, t->unit);
    EXPECT_EQ_STR_NULL(cases[i].device_class, t->device_class);
    EXPECT_EQ_STR_NULL(cases[i].name_format, t->name_format);
    EXPECT_EQ_INT(cases[i].accuracy_decimals,
                  t->has_accuracy_decimals ? t->accuracy_decimals : -1);
    EXPECT_EQ_INT(cases[i].binary, t->binary);
  }

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(types); i++)
    wha_type_free(types + i);

  /* Two blocks for the same values. */
  wha_type_t duplicates[] = {{"load"}, {"percent"}, {"load"}};
  c.types = duplicates;
  c.types_num = STATIC_ARRAY_SIZE(duplicates);
  EXPECT_EQ_INT(EINVAL, wha_resolve_types(&c));

  return 0;
}

DEF_TEST(formats) {
  char buf[WHA_PAYLOAD_SIZE];

  /* The most specific block applies; what is built in for the link state is
   * more specific than a block for all gauges, but not than one for it. */
  wha_type_t types[] = {
      {"gauge", NULL, "plug", .binary = true, .plugin = "connectivity",
       .type_instance = "interface_status",
       .id_format = "link_%{plugin_instance}",
       .name_format = "Link %{plugin_instance}"},
      {"gauge", "ppm", "carbon_dioxide"},
      {"if_octets", "B/s", "data_rate", .plugin = "interface",
       .id_format = "%{plugin}_%{plugin_instance}_%{ds_name}",
       .name_format = "%{host} %{type} %{ds_name}%{type_instance}"},
      {"load", .data_source = "midterm", .name_format = "Load (5 min)"},
      {"load", .data_source = "shortterm", .name_format = "Load (1 min)"},
      {"load", .has_accuracy_decimals = true, .accuracy_decimals = 1},
  };
  wha_conf_t fmt = conf;
  fmt.types = types;
  fmt.types_num = STATIC_ARRAY_SIZE(types);
  for (size_t i = 1; i < STATIC_ARRAY_SIZE(types); i++)
    OK(wha_type_cmp(types + i - 1, types + i) < 0);

  data_set_t ds_gauge = {"gauge", 1, dsrc_gauge};
  value_list_t vl_link = {
      .values = &(value_t){.gauge = 1},
      .values_len = 1,
      .interval = TIME_T_TO_CDTIME_T_STATIC(10),
      .host = "host.example.com",
      .plugin = "connectivity",
      .plugin_instance = "eth0",
      .type = "gauge",
      .type_instance = "interface_status",
  };
  CHECK_ZERO(wha_format_discovery_topic(buf, sizeof(buf), &fmt, &ds_gauge,
                                        &vl_link, 0));
  EXPECT_EQ_STR("homeassistant/binary_sensor/host_example_com/link_eth0/config",
                buf);
  CHECK_ZERO(
      wha_format_discovery(buf, sizeof(buf), &fmt, &ds_gauge, &vl_link, 0));
  OK(strstr(buf,
            "{\"name\":\"Link eth0\","
            "\"unique_id\":\"collectd_host_example_com_link_eth0\",") == buf);
  OK(strstr(buf, "\"device_class\":\"plug\"") != NULL);

  /* Each data source needs an ID of its own. */
  CHECK_ZERO(wha_format_discovery_topic(buf, sizeof(buf), &fmt, &ds_if_octets,
                                        &vl_if_octets, 1));
  EXPECT_EQ_STR("homeassistant/sensor/host_example_com/"
                "interface_eth_0__x__tx/config",
                buf);
  CHECK_ZERO(wha_format_discovery(buf, sizeof(buf), &fmt, &ds_if_octets,
                                  &vl_if_octets, 1));
  OK(strstr(buf, "{\"name\":\"host.example.com if_octets tx\",") == buf);

  /* A block may be for one data source of a type. */
  data_source_t dsrc_load[] = {{"shortterm", DS_TYPE_GAUGE, 0, 5000},
                               {"midterm", DS_TYPE_GAUGE, 0, 5000},
                               {"longterm", DS_TYPE_GAUGE, 0, 5000}};
  data_set_t ds_load = {"load", 3, dsrc_load};
  value_list_t vl_load = {
      .values = (value_t[]){{.gauge = 1.25}, {.gauge = 2.25}, {.gauge = 3.25}},
      .values_len = 3,
      .interval = TIME_T_TO_CDTIME_T_STATIC(10),
      .host = "host.example.com",
      .plugin = "load",
      .type = "load",
  };
  char const *load_names[] = {"Load (1 min)", "Load (5 min)", "load longterm"};
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(load_names); i++) {
    char want[64];
    snprintf(want, sizeof(want), "{\"name\":\"%s\",", load_names[i]);
    CHECK_ZERO(
        wha_format_discovery(buf, sizeof(buf), &fmt, &ds_load, &vl_load, i));
    OK(strstr(buf, want) == buf);
  }
  /* The ID is the default. */
  CHECK_ZERO(wha_format_discovery_topic(buf, sizeof(buf), &fmt, &ds_load,
                                        &vl_load, 0));
  EXPECT_EQ_STR("homeassistant/sensor/host_example_com/load_load_shortterm/"
                "config",
                buf);

  /* Other plugins keep the default ID and name. */
  value_list_t vl_other = vl_if_octets;
  sstrncpy(vl_other.plugin, "netlink", sizeof(vl_other.plugin));
  CHECK_ZERO(wha_format_discovery_topic(buf, sizeof(buf), &fmt, &ds_if_octets,
                                        &vl_other, 1));
  EXPECT_EQ_STR("homeassistant/sensor/host_example_com/"
                "netlink_eth_0__x__if_octets_tx/config",
                buf);

  return 0;
}

DEF_TEST(json_string) {
  char buf[64];
  wha_buf_t b = {.ptr = buf, .size = sizeof(buf)};

  wha_buf_json_string(&b, "a\"b\\c\n\x01°");
  OK(!b.truncated);
  EXPECT_EQ_STR("\"a\\\"b\\\\c\\u000a\\u0001°\"", buf);

  return 0;
}

int main(void) {
  RUN_TEST(state_topic);
  RUN_TEST(discovery_topic);
  RUN_TEST(discovery);
  RUN_TEST(lookup_type);
  RUN_TEST(binary_sensor);
  RUN_TEST(value);
  RUN_TEST(state_class);
  RUN_TEST(builtin_types_sorted);
  RUN_TEST(resolve_types);
  RUN_TEST(formats);
  RUN_TEST(json_string);

  END_TEST;
}
