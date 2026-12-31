/**
 * collectd - src/log_logstash.c
 * Copyright (C) 2013       Pierre-Yves Ritschard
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
 *   Pierre-Yves Ritschard <pyr at spootnik.org>
 * Acknowledgements:
 *   This file is largely inspired by logfile.c
 **/

#include "collectd.h"

#include "plugin.h"
#include "utils/common/common.h"
#include "utils/json/json_writer.h"

#if COLLECT_DEBUG
static int log_level = LOG_DEBUG;
#else
static int log_level = LOG_INFO;
#endif /* COLLECT_DEBUG */

static pthread_mutex_t file_lock = PTHREAD_MUTEX_INITIALIZER;

static char *log_file;

static const char *config_keys[] = {"LogLevel", "File"};
static int config_keys_num = STATIC_ARRAY_SIZE(config_keys);

static int log_logstash_config(const char *key, const char *value) {

  if (0 == strcasecmp(key, "LogLevel")) {
    log_level = parse_log_severity(value);
    if (log_level < 0) {
      log_level = LOG_INFO;
      ERROR("log_logstash: invalid loglevel [%s] defaulting to 'info'", value);
      return 1;
    }
  } else if (0 == strcasecmp(key, "File")) {
    sfree(log_file);
    log_file = strdup(value);
  } else {
    return -1;
  }
  return 0;
} /* int log_logstash_config (const char *, const char *) */

/* log_logstash_print adds the log level and the time to the JSON object "w",
 * writes the object to the log file and frees "w". */
static void log_logstash_print(json_writer_t *w, int severity,
                               cdtime_t timestamp_time) {
  FILE *fh;
  bool do_close = false;
  struct tm timestamp_tm;
  char timestamp_str[64];

  json_writer_string(w, "level");
  switch (severity) {
  case LOG_ERR:
    json_writer_string(w, "error");
    break;
  case LOG_WARNING:
    json_writer_string(w, "warning");
    break;
  case LOG_NOTICE:
    json_writer_string(w, "notice");
    break;
  case LOG_INFO:
    json_writer_string(w, "info");
    break;
  case LOG_DEBUG:
    json_writer_string(w, "debug");
    break;
  default:
    json_writer_string(w, "unknown");
    break;
  }

  gmtime_r(&CDTIME_T_TO_TIME_T(timestamp_time), &timestamp_tm);

  /*
   * format time as a UTC ISO 8601 compliant string
   */
  strftime(timestamp_str, sizeof(timestamp_str), "%Y-%m-%dT%H:%M:%SZ",
           &timestamp_tm);
  timestamp_str[sizeof(timestamp_str) - 1] = '\0';

  json_writer_string(w, "@timestamp");
  json_writer_string(w, timestamp_str);
  json_writer_object_close(w);

  /* All errors of the functions above are reported here. */
  char const *json = NULL;
  if (json_writer_get(w, &json) != 0) {
    json_writer_destroy(w);
    fprintf(stderr, "Could not correctly generate JSON message\n");
    return;
  }

  pthread_mutex_lock(&file_lock);

  if (log_file == NULL) {
    fh = stderr;
  } else if (strcasecmp(log_file, "stdout") == 0) {
    fh = stdout;
    do_close = false;
  } else if (strcasecmp(log_file, "stderr") == 0) {
    fh = stderr;
    do_close = false;
  } else {
    fh = fopen(log_file, "a");
    do_close = true;
  }

  if (fh == NULL) {
    fprintf(stderr, "log_logstash plugin: fopen (%s) failed: %s\n", log_file,
            STRERRNO);
  } else {
    fprintf(fh, "%s\n", json);
    if (do_close) {
      fclose(fh);
    } else {
      fflush(fh);
    }
  }
  pthread_mutex_unlock(&file_lock);
  json_writer_destroy(w);
} /* void log_logstash_print */

static void log_logstash_log(int severity, const char *msg,
                             user_data_t __attribute__((unused)) * user_data) {
  if (severity > log_level)
    return;

  json_writer_t *w = json_writer_create();
  if (w == NULL) {
    fprintf(stderr, "Could not allocate JSON generator.\n");
    return;
  }

  json_writer_object_open(w);
  json_writer_string(w, "message");
  json_writer_string(w, msg);

  log_logstash_print(w, severity, cdtime());
} /* void log_logstash_log (int, const char *) */

static void add_field_if_set(json_writer_t *w, char const *name,
                             char const *value) {
  if (strlen(value) == 0)
    return;

  json_writer_string(w, name);
  json_writer_string(w, value);
}

static int log_logstash_notification(const notification_t *n,
                                     user_data_t __attribute__((unused)) *
                                         user_data) {
  json_writer_t *w = json_writer_create();
  if (w == NULL) {
    fprintf(stderr, "Could not allocate JSON generator.\n");
    return 0;
  }

  json_writer_object_open(w);
  json_writer_string(w, "message");
  if (strlen(n->message) > 0) {
    json_writer_string(w, n->message);
  } else {
    json_writer_string(w, "notification without a message");
  }

  add_field_if_set(w, "host", n->host);
  add_field_if_set(w, "plugin", n->plugin);
  add_field_if_set(w, "plugin_instance", n->plugin_instance);
  add_field_if_set(w, "type", n->type);
  add_field_if_set(w, "type_instance", n->type_instance);

  json_writer_string(w, "severity");
  switch (n->severity) {
  case NOTIF_FAILURE:
    json_writer_string(w, "failure");
    break;
  case NOTIF_WARNING:
    json_writer_string(w, "warning");
    break;
  case NOTIF_OKAY:
    json_writer_string(w, "ok");
    break;
  default:
    json_writer_string(w, "unknown");
    break;
  }

  log_logstash_print(w, LOG_INFO, (n->time != 0) ? n->time : cdtime());
  return 0;
} /* int log_logstash_notification */

void module_register(void) {
  plugin_register_config("log_logstash", log_logstash_config, config_keys,
                         config_keys_num);
  plugin_register_log("log_logstash", log_logstash_log,
                      /* user_data = */ NULL);
  plugin_register_notification("log_logstash", log_logstash_notification,
                               /* user_data = */ NULL);
} /* void module_register (void) */
