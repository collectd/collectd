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
 * discovery" device does: for each metric a retained "config" message
 * describing the sensor is published below the discovery prefix, and the
 * values are then published to a state topic of its own.
 *
 * Reference: https://www.home-assistant.io/integrations/mqtt/#mqtt-discovery
 */

#include "collectd.h"

#include "plugin.h"
#include "utils/avltree/avltree.h"
#include "utils/common/common.h"
#include "utils/strbuf/strbuf.h"
#include "utils_cache.h"
#include "utils_complain.h"

#include <mosquitto.h>

#if LIBMOSQUITTO_MAJOR == 0
#error "The write_homeassistant plugin requires libmosquitto 1.0 or later."
#endif

#define WHA_DEFAULT_HOST "localhost"
#define WHA_DEFAULT_PORT 1883
#define WHA_DEFAULT_TOPIC_PREFIX "collectd"
#define WHA_DEFAULT_DISCOVERY_PREFIX "homeassistant"
#define WHA_KEEPALIVE 60
#define WHA_CONNECT_GRACE 10 /* seconds */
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
struct wha_metric_s {
  char *name;
  char *unit;
  char *device_class;
  bool binary;
};
typedef struct wha_metric_s wha_metric_t;

/* What a metric is announced as. */
enum wha_kind_e {
  WHA_KIND_SENSOR, /* a number */
  WHA_KIND_BINARY, /* a binary sensor, on if the value is not zero */
  WHA_KIND_LINK,   /* interface link state */
};
typedef enum wha_kind_e wha_kind_t;

struct wha_conf_s {
  char *name;

  struct mosquitto *mosq;
  bool connected;
  cdtime_t connect_deadline; /* end of the grace period, zero once over */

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

  /* Per-metric overrides from the configuration. */
  wha_metric_t *metrics;
  size_t metrics_num;

  /* Discovery topics which have been published on the current connection. */
  c_avl_tree_t *announced;

  /* Used by the network thread only. That has no plugin context, which
   * c_complain() depends on. */
  bool complained_connect;
  c_complain_t complaint_publish; /* protected by lock */
  pthread_mutex_t lock;
};
typedef struct wha_conf_s wha_conf_t;

/*
 * String helpers
 */

/* Appends "str" as a quoted JSON string. */
static int wha_buf_json_string(strbuf_t *b, char const *str) {
  int status = strbuf_print(b, "\"");
  for (unsigned char const *c = (unsigned char const *)str;
       (*c != 0) && (status == 0); c++) {
    if ((*c == '"') || (*c == '\\'))
      status = strbuf_printf(b, "\\%c", *c);
    else if (*c < 0x20)
      status = strbuf_printf(b, "\\u%04x", (unsigned int)*c);
    else
      status = strbuf_printf(b, "%c", *c);
  }
  if (status == 0)
    status = strbuf_print(b, "\"");
  return status;
}

/* Home Assistant only accepts [a-zA-Z0-9_-] in the node ID and object ID parts
 * of a discovery topic. */
static void wha_sanitize_id(char *str) {
  if (str == NULL)
    return;
  for (; *str != 0; str++) {
    if (!isalnum((unsigned char)*str) && (*str != '_') && (*str != '-'))
      *str = '_';
  }
}

/* The wildcard characters are not allowed in topics published to. */
static void wha_sanitize_topic(char *str) {
  if (str == NULL)
    return;
  for (; *str != 0; str++) {
    if ((*str == '#') || (*str == '+'))
      *str = '_';
  }
}

static char const *wha_host_name(metric_family_t const *fam) {
  char const *host = label_set_get(fam->resource, "host.name");
  if ((host != NULL) && (host[0] != 0))
    return host;
  return hostname_g;
}

static wha_metric_t const *wha_lookup_metric(wha_conf_t const *conf,
                                             metric_family_t const *fam) {
  for (size_t i = 0; i < conf->metrics_num; i++) {
    if (strcmp(fam->name, conf->metrics[i].name) == 0)
      return conf->metrics + i;
  }
  return NULL;
}

static wha_kind_t wha_entity_kind(wha_conf_t const *conf,
                                  metric_t const *m) {
  metric_family_t const *fam = m->family;
  if (fam->type != METRIC_TYPE_GAUGE)
    return WHA_KIND_SENSOR;

  if (strcmp(fam->name, "collectd_connectivity_interface_status") == 0)
    return WHA_KIND_LINK;

  wha_metric_t const *metric = wha_lookup_metric(conf, fam);
  if ((metric != NULL) && metric->binary)
    return WHA_KIND_BINARY;

  return WHA_KIND_SENSOR;
}

/*
 * Formatting of topics and of the discovery message
 */

static int wha_append_label_values(strbuf_t *b, char const *sep,
                                   label_set_t labels,
                                   char const *skip_name) {
  for (size_t i = 0; i < labels.num; i++) {
    if ((skip_name != NULL) && (strcmp(labels.ptr[i].name, skip_name) == 0))
      continue;
    int status = strbuf_printf(b, "%s%s", sep, labels.ptr[i].value);
    if (status != 0)
      return status;
  }
  return 0;
}

/* State topic: <prefix>/<host>/<metric>[/<resource_values>...][/<label_values>...] */
static int wha_format_state_topic(strbuf_t *b, wha_conf_t const *conf,
                                  metric_t const *m) {
  metric_family_t const *fam = m->family;
  char const *host = wha_host_name(fam);
  int status = 0;

  if ((conf->topic_prefix != NULL) && (conf->topic_prefix[0] != 0))
    status = strbuf_printf(b, "%s/", conf->topic_prefix);
  if (status == 0)
    status = strbuf_printf(b, "%s/%s", host, fam->name);
  if (status == 0)
    status = wha_append_label_values(b, "/", fam->resource, "host.name");
  if (status == 0)
    status = wha_append_label_values(b, "/", m->label, NULL);
  if (status != 0)
    return status;

  wha_sanitize_topic(b->ptr);
  return 0;
}

/* The node ID identifies the host, the object ID the metric on it. */
static int wha_format_ids(strbuf_t *node, strbuf_t *object,
                          metric_t const *m) {
  metric_family_t const *fam = m->family;
  char const *host = wha_host_name(fam);

  int status = strbuf_print(node, host);
  if (status == 0)
    status = strbuf_print(object, fam->name);
  if (status == 0)
    status = wha_append_label_values(object, "_", fam->resource, "host.name");
  if (status == 0)
    status = wha_append_label_values(object, "_", m->label, NULL);
  if (status != 0)
    return status;

  wha_sanitize_id(node->ptr);
  wha_sanitize_id(object->ptr);
  return 0;
}

/* Discovery topic: <discovery prefix>/<component>/<node ID>/<object ID>/config,
 * the component being "sensor" or "binary_sensor". */
static int wha_format_discovery_topic(strbuf_t *b, wha_conf_t const *conf,
                                      metric_t const *m) {
  strbuf_t node_id = STRBUF_CREATE;
  strbuf_t object_id = STRBUF_CREATE;

  int status = wha_format_ids(&node_id, &object_id, m);
  if (status == 0) {
    bool binary = wha_entity_kind(conf, m) != WHA_KIND_SENSOR;
    status = strbuf_printf(b, "%s/%s/%s/%s/config", conf->discovery_prefix,
                           binary ? "binary_sensor" : "sensor", node_id.ptr,
                           object_id.ptr);
  }

  STRBUF_DESTROY(node_id);
  STRBUF_DESTROY(object_id);

  if (status != 0)
    return status;

  wha_sanitize_topic(b->ptr);
  return 0;
}

/* Friendly name of the entity. Home Assistant prefixes it with the name of the
 * device, i.e. the host name, so that is not included here. */
static int wha_format_entity_name(strbuf_t *b, metric_t const *m) {
  metric_family_t const *fam = m->family;
  int status = strbuf_print(b, fam->name);
  if (status == 0)
    status = wha_append_label_values(b, " ", fam->resource, "host.name");
  if (status == 0)
    status = wha_append_label_values(b, " ", m->label, NULL);
  return status;
}

static int wha_format_discovery(strbuf_t *b, wha_conf_t const *conf,
                                metric_t const *m, bool is_rate) {
  metric_family_t const *fam = m->family;
  char const *host = wha_host_name(fam);
  strbuf_t node_id = STRBUF_CREATE;
  strbuf_t object_id = STRBUF_CREATE;
  strbuf_t state_topic = STRBUF_CREATE;
  strbuf_t name = STRBUF_CREATE;
  strbuf_t tmp = STRBUF_CREATE;

  wha_kind_t kind = wha_entity_kind(conf, m);

  int status = wha_format_ids(&node_id, &object_id, m);
  if (status == 0)
    status = wha_format_state_topic(&state_topic, conf, m);
  if (status == 0)
    status = wha_format_entity_name(&name, m);

  if (status == 0)
    status = strbuf_print(b, "{\"name\":");
  if (status == 0)
    status = wha_buf_json_string(b, name.ptr);

  if (status == 0)
    status = strbuf_printf(&tmp, "collectd_%s_%s", node_id.ptr, object_id.ptr);
  if (status == 0)
    status = strbuf_print(b, ",\"unique_id\":");
  if (status == 0)
    status = wha_buf_json_string(b, tmp.ptr);

  if (status == 0)
    status = strbuf_print(b, ",\"state_topic\":");
  if (status == 0)
    status = wha_buf_json_string(b, state_topic.ptr);

  if (status == 0)
    status = strbuf_print(b, ",\"availability_topic\":");
  if (status == 0)
    status = wha_buf_json_string(b, conf->availability_topic);

  wha_metric_t const *metric = wha_lookup_metric(conf, fam);
  char const *device_class = (metric != NULL) ? metric->device_class : NULL;
  char const *unit =
      ((metric != NULL) && (metric->unit != NULL)) ? metric->unit : fam->unit;

  if (kind != WHA_KIND_SENSOR) {
    /* A binary sensor has neither a state class nor a unit. */
    if (kind == WHA_KIND_LINK)
      device_class = "connectivity";
    if (status == 0)
      status = strbuf_print(b, ",\"payload_on\":\"" WHA_PAYLOAD_ON
                               "\",\"payload_off\":\"" WHA_PAYLOAD_OFF "\"");
  } else {
    char const *state_class = "measurement";
    if (!is_rate && (fam->type != METRIC_TYPE_GAUGE))
      state_class = IS_MONOTONIC(fam->type) ? "total_increasing" : "total";
    if (status == 0)
      status = strbuf_printf(b, ",\"state_class\":\"%s\"", state_class);

    if ((status == 0) && (unit != NULL) && (unit[0] != 0)) {
      status = strbuf_print(b, ",\"unit_of_measurement\":");
      if (status == 0)
        status = wha_buf_json_string(b, unit);
    }
  }

  if ((status == 0) && (device_class != NULL)) {
    status = strbuf_print(b, ",\"device_class\":");
    if (status == 0)
      status = wha_buf_json_string(b, device_class);
  }

  /* Calculated rates have many more digits than are meaningful. */
  if ((status == 0) && is_rate && (fam->type != METRIC_TYPE_GAUGE))
    status = strbuf_printf(b, ",\"suggested_display_precision\":%d",
                           WHA_RATE_PRECISION);

  /* Mark the sensor as unavailable when its values stop arriving. */
  double interval = CDTIME_T_TO_DOUBLE(m->interval);
  if ((status == 0) && (interval > 0.0))
    status = strbuf_printf(b, ",\"expire_after\":%.0f", ceil(2.0 * interval));

  strbuf_reset(&tmp);
  if (status == 0)
    status = strbuf_printf(&tmp, "collectd_%s", node_id.ptr);
  if (status == 0)
    status = strbuf_print(b, ",\"device\":{\"identifiers\":[");
  if (status == 0)
    status = wha_buf_json_string(b, tmp.ptr);
  if (status == 0)
    status = strbuf_print(b, "],\"name\":");
  if (status == 0)
    status = wha_buf_json_string(b, host);
  if (status == 0)
    status = strbuf_print(b, ",\"model\":\"" PACKAGE_NAME "\"}");

  if (status == 0)
    status = strbuf_print(b, ",\"origin\":{\"name\":\"" PACKAGE_NAME
                             "\",\"sw_version\":\"" PACKAGE_VERSION
                             "\",\"support_url\":\"https://collectd.org/\"}}");

  STRBUF_DESTROY(node_id);
  STRBUF_DESTROY(object_id);
  STRBUF_DESTROY(state_topic);
  STRBUF_DESTROY(name);
  STRBUF_DESTROY(tmp);
  return status;
}

/* A rate is the quotient of two measured differences, most digits of which are
 * noise. Round it and drop the trailing zeros, e.g. "136.4" or "0". */
static int wha_format_rate(strbuf_t *b, gauge_t rate) {
  if (fabs(rate) >= 1e15) /* would not fit, and has no decimals anyway */
    return strbuf_printf(b, GAUGE_FORMAT, rate);

  size_t start = b->pos;
  int status = strbuf_printf(b, "%.*f", WHA_RATE_PRECISION, rate);
  if (status != 0)
    return status;

  if (strchr(b->ptr + start, '.') != NULL) {
    while ((b->pos > start) && (b->ptr[b->pos - 1] == '0'))
      b->pos--;
    if ((b->pos > start) && (b->ptr[b->pos - 1] == '.'))
      b->pos--;
    b->ptr[b->pos] = 0;
  }
  if (strcmp(b->ptr + start, "-0") == 0) {
    b->pos = start;
    b->ptr[b->pos] = 0;
    return strbuf_print(b, "0");
  }
  return 0;
}

/* Formats the value of one metric. Returns ENOENT if there is no value to
 * publish (yet), and sets "is_rate" if the value is a gauge/rate. */
static int wha_format_value(strbuf_t *b, wha_conf_t const *conf,
                            metric_t const *m, bool *is_rate) {
  metric_family_t const *fam = m->family;

  *is_rate = true;
  if (fam->type == METRIC_TYPE_GAUGE) {
    if (!isfinite(m->value.gauge))
      return ENOENT;
    if (wha_entity_kind(conf, m) != WHA_KIND_SENSOR)
      return strbuf_print(
          b, (m->value.gauge != 0) ? WHA_PAYLOAD_ON : WHA_PAYLOAD_OFF);
    return strbuf_printf(b, GAUGE_FORMAT, m->value.gauge);
  }

  if (conf->store_rates) {
    gauge_t rate = NAN;
    int status = uc_get_rate(m, &rate);
    if ((status != 0) || !isfinite(rate))
      return ENOENT;
    return wha_format_rate(b, rate);
  }

  *is_rate = false;
  return value_marshal_text(b, m->value, fam->type);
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
   * publish the discovery messages again. */
  pthread_mutex_lock(&conf->lock);
  wha_announced_clear(conf);
  conf->connected = true;
  conf->connect_deadline = 0;
  pthread_mutex_unlock(&conf->lock);
}

static void wha_on_disconnect(__attribute__((unused)) struct mosquitto *mosq,
                              void *arg, int rc) {
  wha_conf_t *conf = arg;

  pthread_mutex_lock(&conf->lock);
  conf->connected = false;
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
 * thread, which then (re)connects to the broker on its own. */
static int wha_connect(wha_conf_t *conf) {
  int status;

  if (conf->mosq != NULL)
    return 0;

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
  /* A failure to resolve or reach the broker is retried by the network
   * thread; anything else is a configuration problem. */
  if ((status != MOSQ_ERR_SUCCESS) && (status != MOSQ_ERR_ERRNO) &&
      (status != MOSQ_ERR_EAI)) {
    ERROR("write_homeassistant plugin: mosquitto_connect_async failed: %s",
          mosquitto_strerror(status));
    goto fail;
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

  for (size_t i = 0; i < conf->metrics_num; i++) {
    sfree(conf->metrics[i].name);
    sfree(conf->metrics[i].unit);
    sfree(conf->metrics[i].device_class);
  }
  sfree(conf->metrics);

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

/* Publishes the discovery message for a metric, unless that has been done on
 * this connection already. */
static int wha_announce(wha_conf_t *conf, metric_t const *m, bool is_rate) {
  strbuf_t topic = STRBUF_CREATE;
  strbuf_t payload = STRBUF_CREATE;

  int status = wha_format_discovery_topic(&topic, conf, m);
  if (status != 0) {
    ERROR("write_homeassistant plugin: wha_format_discovery_topic failed "
          "with status %d.",
          status);
    STRBUF_DESTROY(topic);
    return status;
  }

  char *key = strdup(topic.ptr);
  if (key == NULL) {
    STRBUF_DESTROY(topic);
    return ENOMEM;
  }

  /* c_avl_insert returns a positive value if the key exists already. */
  pthread_mutex_lock(&conf->lock);
  status = c_avl_insert(conf->announced, key, /* value = */ NULL);
  pthread_mutex_unlock(&conf->lock);
  if (status != 0) {
    sfree(key);
    STRBUF_DESTROY(topic);
    return (status > 0) ? 0 : ENOMEM;
  }

  status = wha_format_discovery(&payload, conf, m, is_rate);
  if (status != 0)
    ERROR("write_homeassistant plugin: wha_format_discovery failed with "
          "status %d.",
          status);
  else
    status = wha_publish(conf, topic.ptr, payload.ptr, /* retain = */ true);

  if (status != 0) {
    /* Try again with the next value. The key is gone already if the
     * connection has been re-established in the meantime. */
    void *rkey = NULL;
    pthread_mutex_lock(&conf->lock);
    if (c_avl_remove(conf->announced, topic.ptr, &rkey, /* rvalue = */ NULL) ==
        0)
      sfree(rkey);
    pthread_mutex_unlock(&conf->lock);
  }

  STRBUF_DESTROY(topic);
  STRBUF_DESTROY(payload);
  return status;
}

static int wha_write(metric_family_t const *fam, user_data_t *user_data) {
  if ((fam == NULL) || (user_data == NULL) || (user_data->data == NULL))
    return EINVAL;
  wha_conf_t *conf = user_data->data;

  pthread_mutex_lock(&conf->lock);
  int status = wha_connect(conf);
  bool connected = conf->connected;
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

  int ret = 0;
  strbuf_t topic = STRBUF_CREATE;
  strbuf_t payload = STRBUF_CREATE;

  for (size_t i = 0; i < fam->metric.num; i++) {
    metric_t const *m = fam->metric.ptr + i;
    bool is_rate = false;

    strbuf_reset(&topic);
    strbuf_reset(&payload);

    status = wha_format_value(&payload, conf, m, &is_rate);
    if (status == ENOENT) /* no value (yet) */
      continue;
    if (status == 0)
      status = wha_format_state_topic(&topic, conf, m);
    if (status != 0) {
      ERROR("write_homeassistant plugin: formatting the value failed with "
            "status %d.",
            status);
      ret = status;
      continue;
    }

    status = wha_announce(conf, m, is_rate);
    if (status == 0)
      status = wha_publish(conf, topic.ptr, payload.ptr, conf->retain);
    if (status != 0)
      ret = status;
  }

  STRBUF_DESTROY(topic);
  STRBUF_DESTROY(payload);
  return ret;
}

/*
 * Configuration
 */

/*
 * <Metric "temperature">
 *   Unit "°C"
 *   DeviceClass "temperature"
 *   Binary false
 * </Metric>
 */
static int wha_config_metric(wha_conf_t *conf, oconfig_item_t *ci) {
  wha_metric_t metric = {0};

  int status = cf_util_get_string(ci, &metric.name);
  if (status != 0)
    return status;

  for (int i = 0; i < ci->children_num; i++) {
    oconfig_item_t *child = ci->children + i;

    if (strcasecmp("Unit", child->key) == 0)
      status = cf_util_get_string(child, &metric.unit);
    else if (strcasecmp("DeviceClass", child->key) == 0)
      status = cf_util_get_string(child, &metric.device_class);
    else if (strcasecmp("Binary", child->key) == 0)
      status = cf_util_get_boolean(child, &metric.binary);
    else {
      ERROR("write_homeassistant plugin: Unknown config option: %s",
            child->key);
      status = EINVAL;
    }

    if (status != 0)
      break;
  }

  wha_metric_t *tmp = NULL;
  if (status == 0) {
    tmp = realloc(conf->metrics,
                  sizeof(*conf->metrics) * (conf->metrics_num + 1));
    if (tmp == NULL)
      status = ENOMEM;
  }
  if (status != 0) {
    sfree(metric.name);
    sfree(metric.unit);
    sfree(metric.device_class);
    return status;
  }

  conf->metrics = tmp;
  conf->metrics[conf->metrics_num] = metric;
  conf->metrics_num++;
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
 *   <Metric "name">
 *     Unit "unit"
 *     DeviceClass "class"
 *     Binary false
 *   </Metric>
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
    else if (strcasecmp("Metric", child->key) == 0)
      status = wha_config_metric(conf, child);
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

    if (strcasecmp("Node", child->key) == 0)
      wha_config_node(child);
    else
      ERROR("write_homeassistant plugin: Unknown config option: %s",
            child->key);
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
