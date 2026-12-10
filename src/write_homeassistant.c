/**
 * collectd - src/write_homeassistant.c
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

/*
 * Publishes metrics to an MQTT broker in the way a Home Assistant "MQTT
 * discovery" device does: for each data source a retained "config" message
 * describing the sensor is published below the discovery prefix, and the
 * values are then published to a state topic of their own.
 *
 * Reference: https://www.home-assistant.io/integrations/mqtt/#mqtt-discovery
 */

#include "collectd.h"

#include "plugin.h"
#include "utils/avltree/avltree.h"
#include "utils/common/common.h"
#include "utils_cache.h"
#include "utils_complain.h"
#include "utils_subst.h"

#include <mosquitto.h>

#if LIBMOSQUITTO_MAJOR == 0
#error "The write_homeassistant plugin requires libmosquitto 1.0 or later."
#endif

#define WHA_TOPIC_SIZE 1024
#define WHA_PAYLOAD_SIZE 4096
#define WHA_DEFAULT_HOST "localhost"
#define WHA_DEFAULT_PORT 1883
#define WHA_DEFAULT_TOPIC_PREFIX "collectd"
#define WHA_DEFAULT_DISCOVERY_PREFIX "homeassistant"
#define WHA_KEEPALIVE 60
#define WHA_CONNECT_GRACE 10 /* seconds */
#define WHA_CONNECT_RETRY 5  /* seconds */
#define WHA_RATE_PRECISION 2
#define WHA_PAYLOAD_ONLINE "online"
#define WHA_PAYLOAD_OFFLINE "offline"
#define WHA_PAYLOAD_ON "1"
#define WHA_PAYLOAD_OFF "0"
#ifndef SSL_VERIFY_PEER
#define SSL_VERIFY_PEER 1
#endif

/*
 * Data types
 */
struct wha_type_s {
  char *type;
  char *unit;
  char *device_class;
  bool binary; /* a gauge which is either zero or not */
  bool has_binary;
  /* The number of decimals which gauges and rates are rounded to. */
  bool has_accuracy_decimals;
  int accuracy_decimals;
  /* Restrict the entry to the values of one plugin, to one type instance, or
   * to one data source of the type, where the type alone doesn't tell what a
   * value is. */
  char *plugin;
  char *type_instance;
  char *data_source;
  /* Templates for the object ID and the name of the entity, to replace the
   * defaults which are made of the whole identifier. */
  char *id_format;
  char *name_format;
};
typedef struct wha_type_s wha_type_t;

/* What a data source is announced as. */
enum wha_kind_e {
  WHA_KIND_SENSOR, /* a number */
  WHA_KIND_BINARY, /* a binary sensor, on if the value is not zero */
};
typedef enum wha_kind_e wha_kind_t;

enum wha_state_class_e {
  WHA_STATE_CLASS_MEASUREMENT,      /* a gauge or a rate */
  WHA_STATE_CLASS_TOTAL,            /* a raw value which may decrease */
  WHA_STATE_CLASS_TOTAL_INCREASING, /* a raw counter */
};
typedef enum wha_state_class_e wha_state_class_t;

struct wha_conf_s {
  char *name;

  struct mosquitto *mosq;
  bool connected;
  bool available;            /* "online" has been published */
  cdtime_t connect_deadline; /* end of the grace period, zero once over */
  cdtime_t connect_retry;    /* earliest time of the next attempt */

  char *host;
  int port;
  char *client_id;
  char *username;
  char *password;
  int qos;
  char *cacertificatefile;
  char *certificatefile;
  char *certificatekeyfile;
  char *tlsprotocol;
  char *ciphersuite;

  char *topic_prefix;
  char *discovery_prefix;
  char *availability_topic;
  bool store_rates;
  bool retain;

  /* Per-type overrides from the configuration, sorted with wha_type_cmp(). */
  wha_type_t *types;
  size_t types_num;

  /* Discovery topics which have been published on the current connection. */
  c_avl_tree_t *announced;

  /* Used by the network thread only. That has no plugin context, which
   * c_complain() depends on. */
  bool complained_connect;
  c_complain_t complaint_publish; /* protected by lock */
  pthread_mutex_t lock;
};
typedef struct wha_conf_s wha_conf_t;

/* Units and device classes for well-known types. For COUNTER and DERIVE data
 * sources these describe the rate, so they only apply when StoreRates is
 * enabled. Some types only say what a value is together with the plugin that
 * uses them, or with the type instance. The time left that the apcups plugin
 * reports is in minutes or seconds depending on its configuration, so that is
 * not listed.
 *
 * This has to be in the order of wha_type_cmp(): by type, and entries of the
 * same type from the most to the least specific. */
static const wha_type_t wha_builtin_types[] = {
    {"bitrate", "bit/s", "data_rate"},
    {"bool", NULL, NULL, .binary = true},
    {"bytes", "B", "data_size"},
    {"charge", "%", "battery", .plugin = "apcups"},
    {"cpufreq", "Hz", "frequency"},
    {"current", "A", "current"},
    {"delay", "s", "duration", .plugin = "ntpd"},
    {"df_complex", "B", "data_size"},
    {"disk_octets", "B/s", "data_rate"},
    {"disk_ops", "ops/s", NULL},
    {"duration", "s", "duration"},
    {"energy_wh", "Wh", "energy_storage", .plugin = "battery"},
    {"fanspeed", "rpm", NULL},
    {"file_size", "B", "data_size"},
    {"frequency", "Hz", "frequency"},
    /* The link state dispatched by the connectivity plugin. The device class
     * tells what it is, so the interface is all the name needs. */
    {"gauge", NULL, "connectivity", .binary = true, .plugin = "connectivity",
     .type_instance = "interface_status",
     .id_format = "connectivity_%{plugin_instance}",
     .name_format = "%{plugin_instance}"},
    {"humidity", "%", "humidity"},
    {"if_dropped", "packets/s", NULL},
    {"if_errors", "errors/s", NULL},
    {"if_octets", "B/s", "data_rate"},
    {"if_packets", "packets/s", NULL},
    {"ipt_bytes", "B/s", "data_rate"},
    {"ipt_packets", "packets/s", NULL},
    {"memory", "B", "data_size"},
    {"percent", "%", "battery", .plugin = "battery",
     .type_instance = "charged"},
    {"percent", "%", "battery", .plugin = "nut", .type_instance = "charge"},
    {"percent", "%", NULL},
    {"percent_bytes", "%", NULL},
    {"percent_inodes", "%", NULL},
    {"ping", "ms", "duration"},
    {"power", "W", "power"},
    {"pressure", "hPa", "atmospheric_pressure", .plugin = "barometer"},
    {"ps_disk_octets", "B/s", "data_rate"},
    {"ps_disk_ops", "ops/s", NULL},
    {"ps_rss", "B", "data_size"},
    {"ps_vm", "B", "data_size"},
    {"signal_noise", "dBm", "signal_strength"},
    {"signal_power", "dBm", "signal_strength"},
    {"smart_poweron", "s", "duration"},
    {"smart_temperature", "°C", "temperature"},
    {"snr", "dB", "signal_strength"},
    {"swap", "B", "data_size"},
    {"temperature", "°C", "temperature"},
    {"time_dispersion", "s", "duration"},
    {"time_offset", "s", "duration"},
    {"timeleft", "s", "duration", .plugin = "nut"},
    {"total_bytes", "B/s", "data_rate"},
    {"uptime", "s", "duration"},
    {"voltage", "V", "voltage"},
};

/*
 * String helpers
 */
struct wha_buf_s {
  char *ptr;
  size_t size;
  size_t pos;
  bool truncated;
};
typedef struct wha_buf_s wha_buf_t;

__attribute__((format(printf, 2, 3))) static void
wha_buf_printf(wha_buf_t *b, char const *format, ...) {
  if (b->truncated)
    return;

  va_list ap;
  va_start(ap, format);
  int status = vsnprintf(b->ptr + b->pos, b->size - b->pos, format, ap);
  va_end(ap);

  if ((status < 0) || ((size_t)status >= (b->size - b->pos))) {
    b->truncated = true;
    return;
  }
  b->pos += (size_t)status;
}

/* Appends "str" as a quoted JSON string. */
static void wha_buf_json_string(wha_buf_t *b, char const *str) {
  wha_buf_printf(b, "\"");
  for (unsigned char const *c = (unsigned char const *)str; *c != 0; c++) {
    if ((*c == '"') || (*c == '\\'))
      wha_buf_printf(b, "\\%c", *c);
    else if (*c < 0x20)
      wha_buf_printf(b, "\\u%04x", (unsigned int)*c);
    else
      wha_buf_printf(b, "%c", *c);
  }
  wha_buf_printf(b, "\"");
}

/* Home Assistant only accepts [a-zA-Z0-9_-] in the node ID and object ID parts
 * of a discovery topic. */
static void wha_sanitize_id(char *str) {
  for (; *str != 0; str++) {
    if (!isalnum((unsigned char)*str) && (*str != '_') && (*str != '-'))
      *str = '_';
  }
}

/* The wildcard characters are not allowed in topics published to. */
static void wha_sanitize_topic(char *str) {
  for (; *str != 0; str++) {
    if ((*str == '#') || (*str == '+'))
      *str = '_';
  }
}

/* Replaces the %{...} placeholders in "format", as the "set" and
 * "notification" targets do. */
static void wha_subst(char *buf, size_t buf_size, char const *format,
                      data_set_t const *ds, value_list_t const *vl,
                      size_t ds_index) {
  char temp[6 * DATA_MAX_NAME_LEN];

  sstrncpy(buf, format, buf_size);
  if (strchr(buf, '%') == NULL)
    return;

#define REPLACE_FIELD(t, v)                                                    \
  if (subst_string(temp, sizeof(temp), buf, t, v) != NULL)                     \
    sstrncpy(buf, temp, buf_size);
  REPLACE_FIELD("%{host}", vl->host);
  REPLACE_FIELD("%{plugin}", vl->plugin);
  REPLACE_FIELD("%{plugin_instance}", vl->plugin_instance);
  REPLACE_FIELD("%{type}", vl->type);
  REPLACE_FIELD("%{type_instance}", vl->type_instance);
  REPLACE_FIELD("%{ds_name}", ds->ds[ds_index].name);
#undef REPLACE_FIELD
}

/*
 * Units and device classes
 */
static wha_state_class_t wha_state_class(int ds_type, bool store_rates) {
  if ((ds_type == DS_TYPE_GAUGE) || store_rates)
    return WHA_STATE_CLASS_MEASUREMENT;

  /* A raw counter only ever increases, apart from being reset to zero. A
   * DERIVE is signed and may decrease, which must not be taken for a reset. */
  return (ds_type == DS_TYPE_DERIVE) ? WHA_STATE_CLASS_TOTAL
                                     : WHA_STATE_CLASS_TOTAL_INCREASING;
}

/* How much an entry narrows down what it applies to. */
static int wha_type_specificity(wha_type_t const *t) {
  return ((t->plugin != NULL) ? 4 : 0) + ((t->type_instance != NULL) ? 2 : 0) +
         ((t->data_source != NULL) ? 1 : 0);
}

static int wha_strcmp_null(char const *a, char const *b) {
  if ((a == NULL) || (b == NULL))
    return (a != NULL) - (b != NULL);
  return strcmp(a, b);
}

/* Orders entries by type, and those of the same type from the most to the
 * least specific, so that the first one which matches is the best match. */
static int wha_type_cmp(void const *a, void const *b) {
  wha_type_t const *ta = a;
  wha_type_t const *tb = b;

  int status = strcmp(ta->type, tb->type);
  if (status != 0)
    return status;

  status = wha_type_specificity(tb) - wha_type_specificity(ta);
  if (status != 0)
    return status;

  status = wha_strcmp_null(ta->plugin, tb->plugin);
  if (status != 0)
    return status;

  status = wha_strcmp_null(ta->type_instance, tb->type_instance);
  if (status != 0)
    return status;

  return wha_strcmp_null(ta->data_source, tb->data_source);
}

static int wha_type_key_cmp(void const *key, void const *elem) {
  wha_type_t const *t = elem;
  return strcmp(key, t->type);
}

/* Returns the most specific entry of a sorted array which applies to the data
 * source "ds_name" of "vl". */
static wha_type_t const *wha_find_type(wha_type_t const *types,
                                       size_t types_num, value_list_t const *vl,
                                       char const *ds_name) {
  if (types_num == 0)
    return NULL;

  wha_type_t const *t =
      bsearch(vl->type, types, types_num, sizeof(*types), wha_type_key_cmp);
  if (t == NULL)
    return NULL;

  /* bsearch() returns any one of the entries for this type. */
  while ((t > types) && (strcmp(t[-1].type, vl->type) == 0))
    t--;

  for (; (t < types + types_num) && (strcmp(t->type, vl->type) == 0); t++) {
    if ((t->plugin != NULL) && (strcmp(vl->plugin, t->plugin) != 0))
      continue;
    if ((t->type_instance != NULL) &&
        (strcmp(vl->type_instance, t->type_instance) != 0))
      continue;
    if ((t->data_source != NULL) && (strcmp(ds_name, t->data_source) != 0))
      continue;
    return t;
  }

  return NULL;
}

static wha_type_t const *wha_lookup_type(wha_conf_t const *conf,
                                         value_list_t const *vl,
                                         char const *ds_name,
                                         wha_state_class_t state_class) {
  wha_type_t const *configured =
      wha_find_type(conf->types, conf->types_num, vl, ds_name);

  /* What is built in describes gauges and rates. */
  if (state_class != WHA_STATE_CLASS_MEASUREMENT)
    return configured;

  wha_type_t const *builtin = wha_find_type(
      wha_builtin_types, STATIC_ARRAY_SIZE(wha_builtin_types), vl, ds_name);
  if ((configured == NULL) || (builtin == NULL))
    return (configured != NULL) ? configured : builtin;

  /* The configuration wins, unless what is built in is more specific. */
  return (wha_type_specificity(builtin) > wha_type_specificity(configured))
             ? builtin
             : configured;
}

static wha_type_t const *wha_ds_type(wha_conf_t const *conf,
                                     data_set_t const *ds,
                                     value_list_t const *vl, size_t ds_index) {
  return wha_lookup_type(
      conf, vl, ds->ds[ds_index].name,
      wha_state_class(ds->ds[ds_index].type, conf->store_rates));
}

/* Returns the number of decimals to round a value to, or -1 to publish it as
 * it is. This is what "accuracy_decimals" is to ESPHome: it limits what is
 * published, and is announced as the precision to display as well. */
static int wha_accuracy_decimals(wha_conf_t const *conf, data_set_t const *ds,
                                 value_list_t const *vl, size_t ds_index) {
  int ds_type = ds->ds[ds_index].type;

  /* Raw counters are integers. */
  if (wha_state_class(ds_type, conf->store_rates) !=
      WHA_STATE_CLASS_MEASUREMENT)
    return -1;

  wha_type_t const *type = wha_ds_type(conf, ds, vl, ds_index);
  if ((type != NULL) && type->has_accuracy_decimals)
    return type->accuracy_decimals;

  /* A rate is the quotient of two measured differences, most digits of which
   * are noise. */
  return (ds_type == DS_TYPE_GAUGE) ? -1 : WHA_RATE_PRECISION;
}

static wha_kind_t wha_entity_kind(wha_conf_t const *conf, data_set_t const *ds,
                                  value_list_t const *vl, size_t ds_index) {
  if (ds->ds[ds_index].type != DS_TYPE_GAUGE)
    return WHA_KIND_SENSOR;

  wha_type_t const *type = wha_ds_type(conf, ds, vl, ds_index);
  if ((type != NULL) && type->binary)
    return WHA_KIND_BINARY;

  return WHA_KIND_SENSOR;
}

/*
 * Formatting of topics and of the discovery message
 */

/* State topic: <prefix>/<host>/<plugin>[-<instance>]/<type>[-<instance>], with
 * the name of the data source appended if the type has more than one. */
static int wha_format_state_topic(char *buf, size_t buf_size,
                                  wha_conf_t const *conf, data_set_t const *ds,
                                  value_list_t const *vl, size_t ds_index) {
  char name[WHA_TOPIC_SIZE];
  wha_buf_t b = {.ptr = buf, .size = buf_size};

  int status = FORMAT_VL(name, sizeof(name), vl);
  if (status != 0)
    return status;

  if ((conf->topic_prefix != NULL) && (conf->topic_prefix[0] != 0))
    wha_buf_printf(&b, "%s/", conf->topic_prefix);
  wha_buf_printf(&b, "%s", name);
  if (ds->ds_num > 1)
    wha_buf_printf(&b, "/%s", ds->ds[ds_index].name);
  if (b.truncated)
    return ENOBUFS;

  wha_sanitize_topic(buf);
  return 0;
}

/* The node ID identifies the host, the object ID the data source on it. */
static int wha_format_ids(char *node_id, size_t node_id_size, char *object_id,
                          size_t object_id_size, wha_conf_t const *conf,
                          data_set_t const *ds, value_list_t const *vl,
                          size_t ds_index) {
  wha_buf_t node = {.ptr = node_id, .size = node_id_size};
  wha_buf_t object = {.ptr = object_id, .size = object_id_size};

  wha_buf_printf(&node, "%s", vl->host);

  wha_type_t const *type = wha_ds_type(conf, ds, vl, ds_index);
  if ((type != NULL) && (type->id_format != NULL)) {
    wha_subst(object_id, object_id_size, type->id_format, ds, vl, ds_index);
  } else {
    wha_buf_printf(&object, "%s", vl->plugin);
    if (vl->plugin_instance[0] != 0)
      wha_buf_printf(&object, "_%s", vl->plugin_instance);
    wha_buf_printf(&object, "_%s", vl->type);
    if (vl->type_instance[0] != 0)
      wha_buf_printf(&object, "_%s", vl->type_instance);
    if (ds->ds_num > 1)
      wha_buf_printf(&object, "_%s", ds->ds[ds_index].name);
  }

  if (node.truncated || object.truncated)
    return ENOBUFS;

  wha_sanitize_id(node_id);
  wha_sanitize_id(object_id);
  return 0;
}

/* Discovery topic: <discovery prefix>/<component>/<node ID>/<object ID>/config,
 * the component being "sensor" or "binary_sensor". */
static int wha_format_discovery_topic(char *buf, size_t buf_size,
                                      wha_conf_t const *conf,
                                      data_set_t const *ds,
                                      value_list_t const *vl, size_t ds_index) {
  char node_id[DATA_MAX_NAME_LEN];
  char object_id[5 * DATA_MAX_NAME_LEN];
  wha_buf_t b = {.ptr = buf, .size = buf_size};

  int status = wha_format_ids(node_id, sizeof(node_id), object_id,
                              sizeof(object_id), conf, ds, vl, ds_index);
  if (status != 0)
    return status;

  bool binary = wha_entity_kind(conf, ds, vl, ds_index) == WHA_KIND_BINARY;
  wha_buf_printf(&b, "%s/%s/%s/%s/config", conf->discovery_prefix,
                 binary ? "binary_sensor" : "sensor", node_id, object_id);
  if (b.truncated)
    return ENOBUFS;

  wha_sanitize_topic(buf);
  return 0;
}

/* Friendly name of the entity. Home Assistant prefixes it with the name of the
 * device, i.e. the host name, so that is not included here. */
static void wha_format_entity_name(wha_buf_t *b, wha_type_t const *type,
                                   data_set_t const *ds, value_list_t const *vl,
                                   size_t ds_index) {
  if ((type != NULL) && (type->name_format != NULL)) {
    char name[6 * DATA_MAX_NAME_LEN];
    wha_subst(name, sizeof(name), type->name_format, ds, vl, ds_index);
    wha_buf_printf(b, "%s", name);
    return;
  }

  wha_buf_printf(b, "%s", vl->plugin);
  if (vl->plugin_instance[0] != 0)
    wha_buf_printf(b, "-%s", vl->plugin_instance);

  /* Many plugins use a type of the same name, e.g. "memory/memory-used". */
  if (strcmp(vl->plugin, vl->type) != 0) {
    wha_buf_printf(b, " %s", vl->type);
    if (vl->type_instance[0] != 0)
      wha_buf_printf(b, "-%s", vl->type_instance);
  } else if (vl->type_instance[0] != 0) {
    wha_buf_printf(b, " %s", vl->type_instance);
  }

  if (ds->ds_num > 1)
    wha_buf_printf(b, " %s", ds->ds[ds_index].name);
}

static int wha_format_discovery(char *buf, size_t buf_size,
                                wha_conf_t const *conf, data_set_t const *ds,
                                value_list_t const *vl, size_t ds_index) {
  char node_id[DATA_MAX_NAME_LEN];
  char object_id[5 * DATA_MAX_NAME_LEN];
  char state_topic[WHA_TOPIC_SIZE];
  char name[6 * DATA_MAX_NAME_LEN];
  char tmp[7 * DATA_MAX_NAME_LEN];
  wha_buf_t b = {.ptr = buf, .size = buf_size};
  wha_buf_t name_buf = {.ptr = name, .size = sizeof(name)};

  int ds_type = ds->ds[ds_index].type;
  wha_state_class_t state_class = wha_state_class(ds_type, conf->store_rates);
  wha_type_t const *type = wha_ds_type(conf, ds, vl, ds_index);
  wha_kind_t kind = wha_entity_kind(conf, ds, vl, ds_index);

  int status = wha_format_ids(node_id, sizeof(node_id), object_id,
                              sizeof(object_id), conf, ds, vl, ds_index);
  if (status != 0)
    return status;

  status = wha_format_state_topic(state_topic, sizeof(state_topic), conf, ds,
                                  vl, ds_index);
  if (status != 0)
    return status;

  wha_format_entity_name(&name_buf, type, ds, vl, ds_index);
  if (name_buf.truncated)
    return ENOBUFS;

  wha_buf_printf(&b, "{\"name\":");
  wha_buf_json_string(&b, name);

  ssnprintf(tmp, sizeof(tmp), "collectd_%s_%s", node_id, object_id);
  wha_buf_printf(&b, ",\"unique_id\":");
  wha_buf_json_string(&b, tmp);

  wha_buf_printf(&b, ",\"state_topic\":");
  wha_buf_json_string(&b, state_topic);

  wha_buf_printf(&b, ",\"availability_topic\":");
  wha_buf_json_string(&b, conf->availability_topic);

  if (kind == WHA_KIND_BINARY) {
    /* A binary sensor has neither a state class nor a unit. */
    wha_buf_printf(&b, ",\"payload_on\":\"" WHA_PAYLOAD_ON
                       "\",\"payload_off\":\"" WHA_PAYLOAD_OFF "\"");
  } else {
    static char const *const state_classes[] = {
        [WHA_STATE_CLASS_MEASUREMENT] = "measurement",
        [WHA_STATE_CLASS_TOTAL] = "total",
        [WHA_STATE_CLASS_TOTAL_INCREASING] = "total_increasing",
    };
    wha_buf_printf(&b, ",\"state_class\":\"%s\"", state_classes[state_class]);

    if ((type != NULL) && (type->unit != NULL) && (type->unit[0] != 0)) {
      wha_buf_printf(&b, ",\"unit_of_measurement\":");
      wha_buf_json_string(&b, type->unit);
    }
  }

  if ((type != NULL) && (type->device_class != NULL) &&
      (type->device_class[0] != 0)) {
    wha_buf_printf(&b, ",\"device_class\":");
    wha_buf_json_string(&b, type->device_class);
  }

  int decimals = wha_accuracy_decimals(conf, ds, vl, ds_index);
  if ((kind != WHA_KIND_BINARY) && (decimals >= 0))
    wha_buf_printf(&b, ",\"suggested_display_precision\":%d", decimals);

  /* Mark the sensor as unavailable when its values stop arriving. */
  double interval = CDTIME_T_TO_DOUBLE(vl->interval);
  if (interval > 0.0)
    wha_buf_printf(&b, ",\"expire_after\":%.0f", ceil(2.0 * interval));

  ssnprintf(tmp, sizeof(tmp), "collectd_%s", node_id);
  wha_buf_printf(&b, ",\"device\":{\"identifiers\":[");
  wha_buf_json_string(&b, tmp);
  wha_buf_printf(&b, "],\"name\":");
  wha_buf_json_string(&b, vl->host);
  wha_buf_printf(&b, ",\"model\":\"" PACKAGE_NAME "\"}");

  wha_buf_printf(&b, ",\"origin\":{\"name\":\"" PACKAGE_NAME
                     "\",\"sw_version\":\"" PACKAGE_VERSION
                     "\",\"support_url\":\"https://collectd.org/\"}}");

  if (b.truncated)
    return ENOBUFS;
  return 0;
}

/* Rounds a gauge or a rate to "decimals" decimals and drops the trailing
 * zeros, e.g. "136.4" or "0". Values which only differ in the digits beyond
 * that are published as the same state, rather than as a change. */
static void wha_format_gauge(wha_buf_t *b, gauge_t value, int decimals) {
  /* Too large a value would not fit, and has no decimals anyway. */
  if ((decimals < 0) || (fabs(value) >= 1e15)) {
    wha_buf_printf(b, GAUGE_FORMAT, value);
    return;
  }

  size_t start = b->pos;
  wha_buf_printf(b, "%.*f", decimals, value);
  if (b->truncated)
    return;

  if (strchr(b->ptr + start, '.') != NULL) {
    while (b->ptr[b->pos - 1] == '0')
      b->pos--;
    if (b->ptr[b->pos - 1] == '.')
      b->pos--;
    b->ptr[b->pos] = 0;
  }
  if (strcmp(b->ptr + start, "-0") == 0) {
    b->pos = start;
    wha_buf_printf(b, "0");
  }
}

/* Formats the value of one data source: the rate if "rates" is given, the
 * raw value otherwise. Returns ENOENT if there is no value to publish (yet). */
static int wha_format_value(char *buf, size_t buf_size, wha_conf_t const *conf,
                            data_set_t const *ds, value_list_t const *vl,
                            size_t ds_index, gauge_t const *rates) {
  int ds_type = ds->ds[ds_index].type;
  int decimals = wha_accuracy_decimals(conf, ds, vl, ds_index);
  wha_buf_t b = {.ptr = buf, .size = buf_size};

  if (ds_type == DS_TYPE_GAUGE) {
    if (!isfinite(vl->values[ds_index].gauge))
      return ENOENT;
    wha_format_gauge(&b, vl->values[ds_index].gauge, decimals);
  } else if (rates != NULL) {
    if (!isfinite(rates[ds_index]))
      return ENOENT;
    wha_format_gauge(&b, rates[ds_index], decimals);
  } else {
    if (ds_type == DS_TYPE_COUNTER)
      wha_buf_printf(&b, "%" PRIu64, (uint64_t)vl->values[ds_index].counter);
    else if (ds_type == DS_TYPE_DERIVE)
      wha_buf_printf(&b, "%" PRIi64, vl->values[ds_index].derive);
    else if (ds_type == DS_TYPE_ABSOLUTE)
      wha_buf_printf(&b, "%" PRIu64, vl->values[ds_index].absolute);
    else
      return EINVAL;
  }

  return b.truncated ? ENOBUFS : 0;
}

/*
 * MQTT connection
 */
static void wha_announced_clear(wha_conf_t *conf) {
  void *key;
  void *value;

  while (c_avl_pick(conf->announced, &key, &value) == 0)
    sfree(key);
}

static void wha_on_connect(struct mosquitto *mosq, void *arg, int rc) {
  wha_conf_t *conf = arg;

  if (rc != 0) {
    if (!conf->complained_connect)
      ERROR("write_homeassistant plugin: broker \"%s:%d\" refused the "
            "connection: %s",
            conf->host, conf->port, mosquitto_connack_string(rc));
    conf->complained_connect = true;
    return;
  }

  if (conf->complained_connect)
    INFO("write_homeassistant plugin: connected to broker \"%s:%d\"",
         conf->host, conf->port);
  conf->complained_connect = false;

  int status = mosquitto_publish(
      mosq, /* message_id = */ NULL, conf->availability_topic,
      (int)strlen(WHA_PAYLOAD_ONLINE), WHA_PAYLOAD_ONLINE, conf->qos,
      /* retain = */ true);
  if (status != MOSQ_ERR_SUCCESS)
    ERROR("write_homeassistant plugin: publishing to \"%s\" failed: %s",
          conf->availability_topic, mosquitto_strerror(status));

  /* The broker may have lost its retained messages while we were away, so
   * publish the discovery messages again. If "online" could not be published,
   * wha_write() tries again. */
  pthread_mutex_lock(&conf->lock);
  wha_announced_clear(conf);
  conf->connected = true;
  conf->available = (status == MOSQ_ERR_SUCCESS);
  conf->connect_deadline = 0;
  pthread_mutex_unlock(&conf->lock);
}

static void wha_on_disconnect(__attribute__((unused)) struct mosquitto *mosq,
                              void *arg, int rc) {
  wha_conf_t *conf = arg;

  pthread_mutex_lock(&conf->lock);
  conf->connected = false;
  conf->available = false;
  pthread_mutex_unlock(&conf->lock);

  /* This is called for refused connections as well. */
  if ((rc != 0) && !conf->complained_connect) {
    WARNING("write_homeassistant plugin: lost connection to broker "
            "\"%s:%d\": %s",
            conf->host, conf->port, mosquitto_strerror(rc));
    conf->complained_connect = true;
  }
}

/* Sets the defaults which depend on the name of the local host. That is not
 * known yet when the configuration is being read. */
static int wha_set_local_names(wha_conf_t *conf) {
  /* The mqtt plugin defaults to the plain host name. A broker only allows one
   * connection per client ID, so don't use the same one. */
  if (conf->client_id == NULL) {
    conf->client_id = ssnprintf_alloc("collectd-ha-%s", hostname_g);
    if (conf->client_id == NULL)
      return ENOMEM;
  }

  /* This describes the collectd instance rather than a host that metrics are
   * about, so it gets a level less than the state topics have. */
  if (conf->availability_topic == NULL) {
    if ((conf->topic_prefix != NULL) && (conf->topic_prefix[0] != 0))
      conf->availability_topic =
          ssnprintf_alloc("%s/%s/status", conf->topic_prefix, hostname_g);
    else
      conf->availability_topic = ssnprintf_alloc("%s/status", hostname_g);
    if (conf->availability_topic == NULL)
      return ENOMEM;
    wha_sanitize_topic(conf->availability_topic);
  }

  return 0;
}

/* Must hold conf->lock when calling. Creates the client and starts the network
 * thread, which then reconnects to the broker on its own. */
static int wha_connect(wha_conf_t *conf) {
  int status;

  if (conf->mosq != NULL)
    return 0;

  if (cdtime() < conf->connect_retry)
    return ENOTCONN;

  status = wha_set_local_names(conf);
  if (status != 0) {
    ERROR("write_homeassistant plugin: out of memory.");
    return status;
  }

  struct mosquitto *mosq = mosquitto_new(conf->client_id,
                                         /* clean_session = */ true, conf);
  if (mosq == NULL) {
    ERROR("write_homeassistant plugin: mosquitto_new failed: %s", STRERRNO);
    return -1;
  }

  mosquitto_connect_callback_set(mosq, wha_on_connect);
  mosquitto_disconnect_callback_set(mosq, wha_on_disconnect);
  mosquitto_reconnect_delay_set(mosq, /* delay = */ 1, /* delay_max = */ 30,
                                /* exponential_backoff = */ true);

  /* If we go away without saying goodbye the broker marks all of our sensors
   * as unavailable. */
  status = mosquitto_will_set(mosq, conf->availability_topic,
                              (int)strlen(WHA_PAYLOAD_OFFLINE),
                              WHA_PAYLOAD_OFFLINE, conf->qos,
                              /* retain = */ true);
  if (status != MOSQ_ERR_SUCCESS) {
    ERROR("write_homeassistant plugin: mosquitto_will_set failed: %s",
          mosquitto_strerror(status));
    goto fail;
  }

  if (conf->cacertificatefile != NULL) {
    status = mosquitto_tls_set(mosq, conf->cacertificatefile, NULL,
                               conf->certificatefile, conf->certificatekeyfile,
                               /* pw_callback = */ NULL);
    if (status != MOSQ_ERR_SUCCESS) {
      ERROR("write_homeassistant plugin: mosquitto_tls_set failed: %s",
            mosquitto_strerror(status));
      goto fail;
    }

    status = mosquitto_tls_opts_set(mosq, SSL_VERIFY_PEER, conf->tlsprotocol,
                                    conf->ciphersuite);
    if (status != MOSQ_ERR_SUCCESS) {
      ERROR("write_homeassistant plugin: mosquitto_tls_opts_set failed: %s",
            mosquitto_strerror(status));
      goto fail;
    }
  }

  if (conf->username != NULL) {
    status = mosquitto_username_pw_set(mosq, conf->username, conf->password);
    if (status != MOSQ_ERR_SUCCESS) {
      ERROR("write_homeassistant plugin: mosquitto_username_pw_set failed: %s",
            mosquitto_strerror(status));
      goto fail;
    }
  }

  status = mosquitto_connect_async(mosq, conf->host, conf->port, WHA_KEEPALIVE);
  if (status != MOSQ_ERR_SUCCESS) {
    /* The network thread only reconnects once a first attempt got as far as
     * the broker. If that fails right away, which it does when a broker on
     * the local host is not listening yet, the thread would wait forever, so
     * start again from scratch later. */
    if (!conf->complained_connect)
      ERROR("write_homeassistant plugin: connecting to broker \"%s:%d\" "
            "failed: %s",
            conf->host, conf->port, mosquitto_strerror(status));
    conf->complained_connect = true;
    conf->connect_retry = cdtime() + TIME_T_TO_CDTIME_T(WHA_CONNECT_RETRY);
    mosquitto_destroy(mosq);
    return ENOTCONN;
  }

  status = mosquitto_loop_start(mosq);
  if (status != MOSQ_ERR_SUCCESS) {
    ERROR("write_homeassistant plugin: mosquitto_loop_start failed: %s",
          mosquitto_strerror(status));
    goto fail;
  }

  conf->mosq = mosq;
  conf->connect_deadline = cdtime() + TIME_T_TO_CDTIME_T(WHA_CONNECT_GRACE);
  return 0;

fail:
  mosquitto_destroy(mosq);
  return -1;
}

static void wha_type_free(wha_type_t *type) {
  sfree(type->type);
  sfree(type->unit);
  sfree(type->device_class);
  sfree(type->plugin);
  sfree(type->type_instance);
  sfree(type->data_source);
  sfree(type->id_format);
  sfree(type->name_format);
}

static void wha_free(void *arg) {
  wha_conf_t *conf = arg;

  if (conf == NULL)
    return;

  if (conf->mosq != NULL) {
    pthread_mutex_lock(&conf->lock);
    bool connected = conf->connected;
    pthread_mutex_unlock(&conf->lock);

    /* A clean disconnect does not trigger the will. */
    if (connected)
      (void)mosquitto_publish(
          conf->mosq, /* message_id = */ NULL, conf->availability_topic,
          (int)strlen(WHA_PAYLOAD_OFFLINE), WHA_PAYLOAD_OFFLINE, conf->qos,
          /* retain = */ true);

    /* The network thread sends what is queued and then exits, unless there is
     * no connection, in which case it has to be cancelled. */
    int status = mosquitto_disconnect(conf->mosq);
    (void)mosquitto_loop_stop(conf->mosq,
                              /* force = */ status != MOSQ_ERR_SUCCESS);
    mosquitto_destroy(conf->mosq);
  }

  if (conf->announced != NULL) {
    wha_announced_clear(conf);
    c_avl_destroy(conf->announced);
  }

  for (size_t i = 0; i < conf->types_num; i++)
    wha_type_free(conf->types + i);
  sfree(conf->types);

  sfree(conf->name);
  sfree(conf->host);
  sfree(conf->client_id);
  sfree(conf->username);
  sfree(conf->password);
  sfree(conf->cacertificatefile);
  sfree(conf->certificatefile);
  sfree(conf->certificatekeyfile);
  sfree(conf->tlsprotocol);
  sfree(conf->ciphersuite);
  sfree(conf->topic_prefix);
  sfree(conf->discovery_prefix);
  sfree(conf->availability_topic);
  pthread_mutex_destroy(&conf->lock);
  sfree(conf);
}

static int wha_publish(wha_conf_t *conf, char const *topic, char const *payload,
                       bool retain) {
  int status =
      mosquitto_publish(conf->mosq, /* message_id = */ NULL, topic,
                        (int)strlen(payload), payload, conf->qos, retain);

  pthread_mutex_lock(&conf->lock);
  if (status != MOSQ_ERR_SUCCESS)
    c_complain(LOG_ERR, &conf->complaint_publish,
               "write_homeassistant plugin: mosquitto_publish failed: %s",
               (status == MOSQ_ERR_ERRNO) ? STRERRNO
                                          : mosquitto_strerror(status));
  else
    c_release(LOG_INFO, &conf->complaint_publish,
              "write_homeassistant plugin: publishing to broker \"%s:%d\" "
              "works again",
              conf->host, conf->port);
  pthread_mutex_unlock(&conf->lock);

  return (status == MOSQ_ERR_SUCCESS) ? 0 : -1;
}

/* Publishes the discovery message for a data source, unless that has been done
 * on this connection already. */
static int wha_announce(wha_conf_t *conf, data_set_t const *ds,
                        value_list_t const *vl, size_t ds_index) {
  char topic[WHA_TOPIC_SIZE];
  char payload[WHA_PAYLOAD_SIZE];

  int status =
      wha_format_discovery_topic(topic, sizeof(topic), conf, ds, vl, ds_index);
  if (status != 0) {
    ERROR("write_homeassistant plugin: wha_format_discovery_topic failed "
          "with status %d.",
          status);
    return status;
  }

  char *key = strdup(topic);
  if (key == NULL)
    return ENOMEM;

  /* c_avl_insert returns a positive value if the key exists already. */
  pthread_mutex_lock(&conf->lock);
  status = c_avl_insert(conf->announced, key, /* value = */ NULL);
  pthread_mutex_unlock(&conf->lock);
  if (status != 0) {
    sfree(key);
    return (status > 0) ? 0 : ENOMEM;
  }

  status =
      wha_format_discovery(payload, sizeof(payload), conf, ds, vl, ds_index);
  if (status != 0)
    ERROR("write_homeassistant plugin: wha_format_discovery failed with "
          "status %d.",
          status);
  else
    status = wha_publish(conf, topic, payload, /* retain = */ true);

  if (status != 0) {
    /* Try again with the next value. The key is gone already if the
     * connection has been re-established in the meantime. */
    void *rkey = NULL;
    pthread_mutex_lock(&conf->lock);
    if (c_avl_remove(conf->announced, topic, &rkey, /* rvalue = */ NULL) == 0)
      sfree(rkey);
    pthread_mutex_unlock(&conf->lock);
  }

  return status;
}

static int wha_write(data_set_t const *ds, value_list_t const *vl,
                     user_data_t *user_data) {
  if ((user_data == NULL) || (user_data->data == NULL))
    return EINVAL;
  wha_conf_t *conf = user_data->data;

  pthread_mutex_lock(&conf->lock);
  int status = wha_connect(conf);
  bool connected = conf->connected;
  bool available = conf->available;
  if ((status == 0) && !connected) {
    /* The connection is established in the background. Don't complain about
     * the values that are dispatched while the first attempt is under way. */
    if ((conf->connect_deadline == 0) || (cdtime() >= conf->connect_deadline)) {
      conf->connect_deadline = 0;
      c_complain(LOG_ERR, &conf->complaint_publish,
                 "write_homeassistant plugin: not connected to broker "
                 "\"%s:%d\"",
                 conf->host, conf->port);
      status = ENOTCONN;
    }
  }
  pthread_mutex_unlock(&conf->lock);
  if ((status != 0) || !connected)
    return status;

  /* Without this the sensors stay unavailable, whatever is published. */
  if (!available) {
    status = wha_publish(conf, conf->availability_topic, WHA_PAYLOAD_ONLINE,
                         /* retain = */ true);
    if (status != 0)
      return status;

    pthread_mutex_lock(&conf->lock);
    if (conf->connected)
      conf->available = true;
    pthread_mutex_unlock(&conf->lock);
  }

  gauge_t *rates = NULL;
  if (conf->store_rates) {
    for (size_t i = 0; i < ds->ds_num; i++) {
      if (ds->ds[i].type == DS_TYPE_GAUGE)
        continue;

      rates = uc_get_rate(ds, vl);
      if (rates == NULL) {
        ERROR("write_homeassistant plugin: uc_get_rate failed.");
        return -1;
      }
      break;
    }
  }

  int ret = 0;
  for (size_t i = 0; i < ds->ds_num; i++) {
    char topic[WHA_TOPIC_SIZE];
    char payload[64];

    status = wha_format_value(payload, sizeof(payload), conf, ds, vl, i, rates);
    if (status == ENOENT) /* no value (yet), or not a number */
      continue;
    /* Binary sensors are always gauges. Their state has to match one of the
     * two payloads announced exactly. */
    if ((status == 0) && (wha_entity_kind(conf, ds, vl, i) == WHA_KIND_BINARY))
      sstrncpy(payload,
               (vl->values[i].gauge != 0) ? WHA_PAYLOAD_ON : WHA_PAYLOAD_OFF,
               sizeof(payload));
    if (status == 0)
      status = wha_format_state_topic(topic, sizeof(topic), conf, ds, vl, i);
    if (status != 0) {
      ERROR("write_homeassistant plugin: formatting the value failed with "
            "status %d.",
            status);
      ret = status;
      continue;
    }

    status = wha_announce(conf, ds, vl, i);
    if (status == 0)
      status = wha_publish(conf, topic, payload, conf->retain);
    if (status != 0)
      ret = status;
  }

  sfree(rates);
  return ret;
}

/*
 * Configuration
 */

/* Whether "general" applies to all the values that "specific" applies to. */
static bool wha_type_covers(wha_type_t const *general,
                            wha_type_t const *specific) {
  if (strcmp(general->type, specific->type) != 0)
    return false;
  if ((general->plugin != NULL) &&
      (wha_strcmp_null(specific->plugin, general->plugin) != 0))
    return false;
  if ((general->type_instance != NULL) &&
      (wha_strcmp_null(specific->type_instance, general->type_instance) != 0))
    return false;
  if ((general->data_source != NULL) &&
      (wha_strcmp_null(specific->data_source, general->data_source) != 0))
    return false;
  return true;
}

static int wha_strdup_unset(char **dest, char const *src) {
  if ((*dest != NULL) || (src == NULL))
    return 0;
  *dest = strdup(src);
  return (*dest != NULL) ? 0 : ENOMEM;
}

/* Options which are not given in a block are those of the closest block which
 * applies to all its values, be that configured or built in. So a block which
 * names the percentages of one plugin, or one data source of a type, still has
 * the unit. Sorts the blocks, which wha_find_type() relies on. */
static int wha_resolve_types(wha_conf_t *conf) {
  if (conf->types_num == 0)
    return 0;

  qsort(conf->types, conf->types_num, sizeof(*conf->types), wha_type_cmp);
  for (size_t i = 1; i < conf->types_num; i++) {
    if (wha_type_cmp(conf->types + i - 1, conf->types + i) != 0)
      continue;
    ERROR("write_homeassistant plugin: There is more than one \"Type\" "
          "block for \"%s\" in node \"%s\".",
          conf->types[i].type, conf->name);
    return EINVAL;
  }

  /* From the least to the most specific block of each type, so that what a
   * block inherits from is complete already. */
  for (size_t i = conf->types_num; i-- > 0;) {
    wha_type_t *type = conf->types + i;
    wha_type_t const *parent = NULL;

    for (size_t j = i + 1; (parent == NULL) && (j < conf->types_num); j++)
      if (wha_type_covers(conf->types + j, type))
        parent = conf->types + j;

    for (size_t j = 0; j < STATIC_ARRAY_SIZE(wha_builtin_types); j++) {
      wha_type_t const *builtin = wha_builtin_types + j;
      if (!wha_type_covers(builtin, type))
        continue;
      /* The first one is the most specific of them. */
      if ((parent == NULL) ||
          (wha_type_specificity(builtin) > wha_type_specificity(parent)))
        parent = builtin;
      break;
    }
    if (parent == NULL)
      continue;

    if (!type->has_binary)
      type->binary = parent->binary;
    if (!type->has_accuracy_decimals) {
      type->has_accuracy_decimals = parent->has_accuracy_decimals;
      type->accuracy_decimals = parent->accuracy_decimals;
    }
    if ((wha_strdup_unset(&type->unit, parent->unit) != 0) ||
        (wha_strdup_unset(&type->device_class, parent->device_class) != 0) ||
        (wha_strdup_unset(&type->id_format, parent->id_format) != 0) ||
        (wha_strdup_unset(&type->name_format, parent->name_format) != 0))
      return ENOMEM;
  }

  return 0;
}

/*
 * <Type "gauge">
 *   Plugin "connectivity"
 *   TypeInstance "interface_status"
 *   DataSource "value"
 *   Unit ""
 *   DeviceClass "connectivity"
 *   Binary true
 *   AccuracyDecimals 0
 *   IDFormat "connectivity_%{plugin_instance}"
 *   EntityNameFormat "%{plugin_instance}"
 * </Type>
 */
static int wha_config_type(wha_conf_t *conf, oconfig_item_t *ci) {
  wha_type_t type = {0};

  int status = cf_util_get_string(ci, &type.type);

  for (int i = 0; (status == 0) && (i < ci->children_num); i++) {
    oconfig_item_t *child = ci->children + i;

    if (strcasecmp("Plugin", child->key) == 0)
      status = cf_util_get_string(child, &type.plugin);
    else if (strcasecmp("TypeInstance", child->key) == 0)
      status = cf_util_get_string(child, &type.type_instance);
    else if (strcasecmp("DataSource", child->key) == 0)
      status = cf_util_get_string(child, &type.data_source);
    else if (strcasecmp("Unit", child->key) == 0)
      status = cf_util_get_string(child, &type.unit);
    else if (strcasecmp("DeviceClass", child->key) == 0)
      status = cf_util_get_string(child, &type.device_class);
    else if (strcasecmp("Binary", child->key) == 0) {
      status = cf_util_get_boolean(child, &type.binary);
      type.has_binary = true;
    } else if (strcasecmp("AccuracyDecimals", child->key) == 0) {
      status = cf_util_get_int(child, &type.accuracy_decimals);
      if ((status == 0) &&
          ((type.accuracy_decimals < 0) || (type.accuracy_decimals > 15))) {
        ERROR("write_homeassistant plugin: AccuracyDecimals must be between "
              "0 and 15.");
        status = EINVAL;
      }
      type.has_accuracy_decimals = true;
    } else if (strcasecmp("IDFormat", child->key) == 0)
      status = cf_util_get_string(child, &type.id_format);
    else if (strcasecmp("EntityNameFormat", child->key) == 0)
      status = cf_util_get_string(child, &type.name_format);
    else {
      ERROR("write_homeassistant plugin: Unknown config option: %s",
            child->key);
      status = EINVAL;
    }
  }

  wha_type_t *tmp = NULL;
  if (status == 0) {
    tmp = realloc(conf->types, sizeof(*conf->types) * (conf->types_num + 1));
    if (tmp == NULL)
      status = ENOMEM;
  }
  if (status != 0) {
    wha_type_free(&type);
    return status;
  }

  conf->types = tmp;
  conf->types[conf->types_num] = type;
  conf->types_num++;
  return 0;
}

/*
 * <Node "name">
 *   Host "example.com"
 *   Port 1883
 *   ClientId "collectd"
 *   User "guest"
 *   Password "secret"
 *   QoS 0
 *   Prefix "collectd"
 *   DiscoveryPrefix "homeassistant"
 *   StoreRates true
 *   Retain false
 *   CACert "ca.pem"                      Enables TLS if set
 *   CertificateFile "client-cert.pem"    optional
 *   CertificateKeyFile "client-key.pem"  optional
 *   TLSProtocol "tlsv1.2"                optional
 *   CipherSuite "ciphers"                optional
 *   <Type "name">
 *     # ...
 *   </Type>
 * </Node>
 */
static int wha_config_node(oconfig_item_t *ci) {
  char cb_name[1024];

  wha_conf_t *conf = calloc(1, sizeof(*conf));
  if (conf == NULL) {
    ERROR("write_homeassistant plugin: calloc failed.");
    return ENOMEM;
  }
  pthread_mutex_init(&conf->lock, /* attr = */ NULL);
  C_COMPLAIN_INIT(&conf->complaint_publish);

  int status = cf_util_get_string(ci, &conf->name);
  if (status != 0) {
    wha_free(conf);
    return status;
  }

  conf->host = strdup(WHA_DEFAULT_HOST);
  conf->port = WHA_DEFAULT_PORT;
  conf->topic_prefix = strdup(WHA_DEFAULT_TOPIC_PREFIX);
  conf->discovery_prefix = strdup(WHA_DEFAULT_DISCOVERY_PREFIX);
  conf->store_rates = true;
  conf->announced = c_avl_create((int (*)(const void *, const void *))strcmp);
  if ((conf->host == NULL) || (conf->topic_prefix == NULL) ||
      (conf->discovery_prefix == NULL) || (conf->announced == NULL)) {
    ERROR("write_homeassistant plugin: out of memory.");
    wha_free(conf);
    return ENOMEM;
  }

  for (int i = 0; i < ci->children_num; i++) {
    oconfig_item_t *child = ci->children + i;

    if (strcasecmp("Host", child->key) == 0)
      status = cf_util_get_string(child, &conf->host);
    else if (strcasecmp("Port", child->key) == 0) {
      int tmp = cf_util_get_port_number(child);
      if (tmp < 0)
        status = EINVAL;
      else
        conf->port = tmp;
    } else if (strcasecmp("ClientId", child->key) == 0)
      status = cf_util_get_string(child, &conf->client_id);
    else if (strcasecmp("User", child->key) == 0)
      status = cf_util_get_string(child, &conf->username);
    else if (strcasecmp("Password", child->key) == 0)
      status = cf_util_get_string(child, &conf->password);
    else if (strcasecmp("QoS", child->key) == 0) {
      int tmp = -1;
      status = cf_util_get_int(child, &tmp);
      if ((status == 0) && ((tmp < 0) || (tmp > 2))) {
        ERROR("write_homeassistant plugin: Not a valid QoS setting.");
        status = EINVAL;
      } else if (status == 0)
        conf->qos = tmp;
    } else if (strcasecmp("Prefix", child->key) == 0)
      status = cf_util_get_string(child, &conf->topic_prefix);
    else if (strcasecmp("DiscoveryPrefix", child->key) == 0)
      status = cf_util_get_string(child, &conf->discovery_prefix);
    else if (strcasecmp("StoreRates", child->key) == 0)
      status = cf_util_get_boolean(child, &conf->store_rates);
    else if (strcasecmp("Retain", child->key) == 0)
      status = cf_util_get_boolean(child, &conf->retain);
    else if (strcasecmp("CACert", child->key) == 0)
      status = cf_util_get_string(child, &conf->cacertificatefile);
    else if (strcasecmp("CertificateFile", child->key) == 0)
      status = cf_util_get_string(child, &conf->certificatefile);
    else if (strcasecmp("CertificateKeyFile", child->key) == 0)
      status = cf_util_get_string(child, &conf->certificatekeyfile);
    else if (strcasecmp("TLSProtocol", child->key) == 0)
      status = cf_util_get_string(child, &conf->tlsprotocol);
    else if (strcasecmp("CipherSuite", child->key) == 0)
      status = cf_util_get_string(child, &conf->ciphersuite);
    else if (strcasecmp("Type", child->key) == 0)
      status = wha_config_type(conf, child);
    else {
      ERROR("write_homeassistant plugin: Unknown config option: %s",
            child->key);
      status = EINVAL;
    }

    if (status != 0)
      break;
  }

  if ((status == 0) && (conf->discovery_prefix[0] == 0)) {
    ERROR("write_homeassistant plugin: DiscoveryPrefix must not be empty.");
    status = EINVAL;
  }

  if (status == 0)
    status = wha_resolve_types(conf);

  if (status != 0) {
    wha_free(conf);
    return status;
  }

  ssnprintf(cb_name, sizeof(cb_name), "write_homeassistant/%s", conf->name);
  return plugin_register_write(cb_name, wha_write,
                               &(user_data_t){
                                   .data = conf,
                                   .free_func = wha_free,
                               });
}

/*
 * <Plugin write_homeassistant>
 *   <Node "name">
 *     # ...
 *   </Node>
 * </Plugin>
 */
static int wha_config(oconfig_item_t *ci) {
  for (int i = 0; i < ci->children_num; i++) {
    oconfig_item_t *child = ci->children + i;

    if (strcasecmp("Node", child->key) != 0) {
      ERROR("write_homeassistant plugin: Unknown config option: %s",
            child->key);
      return EINVAL;
    }

    int status = wha_config_node(child);
    if (status != 0)
      return status;
  }

  return 0;
}

static int wha_init(void) {
  mosquitto_lib_init();
  return 0;
}

void module_register(void) {
  plugin_register_complex_config("write_homeassistant", wha_config);
  plugin_register_init("write_homeassistant", wha_init);
}
