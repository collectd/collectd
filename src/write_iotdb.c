/**
 * collectd - src/write_iotdb.c
 * Copyright (C) 2026       Geng Ziyan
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
 *   Geng Ziyan <3415667974 at qq.com>
 **/

#include "collectd.h"

#include "daemon/plugin.h"
#include "utils/common/common.h"
#include "utils/strbuf/strbuf.h"

#include <arpa/inet.h>
#include <curl/curl.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>

#define IOTDB_DEFAULT_BATCH_SIZE 1024
#define IOTDB_DEFAULT_TABLE_PREFIX "collectd_"
#define IOTDB_INSERT_PATH "/rest/table/v1/insertTablet"
#define IOTDB_NONQUERY_PATH "/rest/table/v1/nonQuery"
#define IOTDB_RESPONSE_MAX_BYTES ((size_t)1024 * 1024)
#define IOTDB_TABLE_NAME_LEN 64
#define IOTDB_CALLBACK_NAME_LEN (DATA_MAX_NAME_LEN + 16)

typedef enum {
  IOTDB_FIELD_DOUBLE,
  IOTDB_FIELD_INT64,
} iotdb_field_type_t;

typedef enum {
  IOTDB_TIME_MS,
  IOTDB_TIME_US,
  IOTDB_TIME_NS,
} iotdb_time_precision_t;

typedef union {
  double d;
  int64_t i;
} iotdb_value_t;

typedef struct {
  uint64_t timestamp;
  char *host;
  char *resource;
  char *labels;
  iotdb_value_t value;
} iotdb_row_t;

typedef struct {
  char *name;
  iotdb_field_type_t field_type;
  bool created;
  bool warned_counter_clip;
  uint64_t dropped_metrics;
  iotdb_row_t *rows;
  size_t rows_num;
  size_t rows_cap;
} iotdb_table_t;

struct iotdb_node_s;
typedef struct iotdb_node_s iotdb_node_t;

typedef int (*iotdb_post_fn)(iotdb_node_t *node, char const *path,
                             char const *body, char *errbuf,
                             size_t errbuf_size);

struct iotdb_node_s {
  char name[DATA_MAX_NAME_LEN];

  char *url;
  char *database;
  char *user;
  char *pass;
  char *credentials;
  bool verify_peer;
  bool verify_host;
  char *cacert;
  char *capath;
  int timeout;
  cdtime_t interval;
  cdtime_t flush_timeout;

  char *table_prefix;
  bool create_tables;
  bool time_precision_set;
  iotdb_time_precision_t time_precision;
  size_t batch_size;

  iotdb_table_t *tables;
  size_t tables_num;
  size_t buffered_rows;
  cdtime_t buffer_init_time;

  iotdb_post_fn post;

  CURL *curl;
  struct curl_slist *headers;
  struct curl_slist *resolve;
  char curl_errbuf[CURL_ERROR_SIZE];

  pthread_mutex_t lock;
  pthread_mutex_t flush_lock;
  pthread_cond_t flush_cond;
  pthread_t flush_thread;
  bool flush_thread_started;
  bool flush_requested;
  bool flush_stop;
  int reference_count;
};

/* The registry owns a reference until configuration rollback or shutdown. */
static iotdb_node_t **iotdb_configured_nodes;
static size_t iotdb_configured_nodes_num;

static int iotdb_json_string(strbuf_t *buf, char const *value) {
  if (strbuf_print(buf, "\"") != 0)
    return ENOMEM;

  if (value != NULL) {
    for (char const *ptr = value; *ptr != '\0'; ptr++) {
      unsigned char c = (unsigned char)*ptr;
      int status;

      switch (c) {
      case '"':
        status = strbuf_print(buf, "\\\"");
        break;
      case '\\':
        status = strbuf_print(buf, "\\\\");
        break;
      case '\b':
        status = strbuf_print(buf, "\\b");
        break;
      case '\f':
        status = strbuf_print(buf, "\\f");
        break;
      case '\n':
        status = strbuf_print(buf, "\\n");
        break;
      case '\r':
        status = strbuf_print(buf, "\\r");
        break;
      case '\t':
        status = strbuf_print(buf, "\\t");
        break;
      default:
        if (c < 0x20)
          status = strbuf_printf(buf, "\\u%04x", (unsigned int)c);
        else
          status = strbuf_printn(buf, ptr, 1);
        break;
      }

      if (status != 0)
        return status;
    }
  }

  return strbuf_print(buf, "\"");
}

static int iotdb_format_labels(strbuf_t *buf, label_set_t labels,
                               char const *skip) {
  if (strbuf_print(buf, "{") != 0)
    return ENOMEM;

  bool first = true;
  for (size_t i = 0; i < labels.num; i++) {
    label_pair_t const *pair = labels.ptr + i;

    if (skip != NULL && strcmp(pair->name, skip) == 0)
      continue;

    if (!first) {
      if (strbuf_print(buf, ",") != 0)
        return ENOMEM;
    }
    first = false;

    int status = iotdb_json_string(buf, pair->name);
    if (status != 0)
      return status;
    if (strbuf_print(buf, ":") != 0)
      return ENOMEM;
    status = iotdb_json_string(buf, pair->value);
    if (status != 0)
      return status;
  }

  return strbuf_print(buf, "}");
}

static uint32_t iotdb_hash_name(char const *name) {
  uint32_t hash = 2166136261u;

  for (char const *ptr = name; *ptr != '\0'; ptr++) {
    hash ^= (uint8_t)*ptr;
    hash *= 16777619u;
  }

  return hash;
}

static char iotdb_sanitize_char(char c) {
  if (c >= 'A' && c <= 'Z')
    return (char)(c - 'A' + 'a');
  if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')
    return c;
  return '_';
}

static int iotdb_format_table_name(strbuf_t *buf, char const *prefix,
                                   char const *family) {
  if (family == NULL || family[0] == '\0')
    return EINVAL;

  /* Reserve room for the underscore and the eight hex digits of the hash. */
  size_t max_len = IOTDB_TABLE_NAME_LEN - 9;
  char name[IOTDB_TABLE_NAME_LEN + 1];
  size_t pos = 0;

  char first = (prefix != NULL && prefix[0] != '\0')
                   ? iotdb_sanitize_char(prefix[0])
                   : iotdb_sanitize_char(family[0]);
  if (first >= '0' && first <= '9')
    name[pos++] = '_';

  if (prefix != NULL) {
    for (char const *ptr = prefix; *ptr != '\0' && pos < max_len; ptr++)
      name[pos++] = iotdb_sanitize_char(*ptr);
  }

  for (char const *ptr = family; *ptr != '\0' && pos < max_len; ptr++)
    name[pos++] = iotdb_sanitize_char(*ptr);

  name[pos++] = '_';
  ssnprintf(name + pos, sizeof(name) - pos, "%08" PRIx32,
            iotdb_hash_name(family));

  return strbuf_print(buf, name);
}

static int iotdb_parse_time_precision(char const *value,
                                      iotdb_time_precision_t *precision) {
  if (strcasecmp(value, "ms") == 0) {
    *precision = IOTDB_TIME_MS;
    return 0;
  }
  if (strcasecmp(value, "us") == 0) {
    *precision = IOTDB_TIME_US;
    return 0;
  }
  if (strcasecmp(value, "ns") == 0) {
    *precision = IOTDB_TIME_NS;
    return 0;
  }

  return EINVAL;
}

static uint64_t iotdb_timestamp(cdtime_t time,
                                iotdb_time_precision_t precision) {
  switch (precision) {
  case IOTDB_TIME_MS:
    return CDTIME_T_TO_MS(time);
  case IOTDB_TIME_US:
    return CDTIME_T_TO_US(time);
  case IOTDB_TIME_NS:
    return CDTIME_T_TO_NS(time);
  }

  return CDTIME_T_TO_MS(time);
}

typedef struct {
  char const *ptr;
  char const *end;
} iotdb_json_cursor_t;

static void iotdb_json_skip_space(iotdb_json_cursor_t *json) {
  while (json->ptr < json->end && (*json->ptr == ' ' || *json->ptr == '\t' ||
                                   *json->ptr == '\r' || *json->ptr == '\n'))
    json->ptr++;
}

static int iotdb_json_parse_string(iotdb_json_cursor_t *json, bool *is_code) {
  if (is_code != NULL)
    *is_code = false;
  if (json->ptr == json->end || *json->ptr != '"')
    return EINVAL;

  char const *start = ++json->ptr;
  bool plain = true;
  while (json->ptr < json->end) {
    unsigned char c = (unsigned char)*json->ptr++;
    if (c == '"') {
      if (is_code != NULL && plain && json->ptr - start == 5 &&
          memcmp(start, "code", 4) == 0)
        *is_code = true;
      return 0;
    }
    if (c < 0x20)
      return EINVAL;
    if (c != '\\')
      continue;

    plain = false;
    if (json->ptr == json->end)
      return EINVAL;
    c = (unsigned char)*json->ptr++;
    if (strchr("\"\\/bfnrt", c) != NULL)
      continue;
    if (c != 'u' || json->end - json->ptr < 4)
      return EINVAL;
    for (int i = 0; i < 4; i++) {
      if (!isxdigit((unsigned char)json->ptr[i]))
        return EINVAL;
    }
    json->ptr += 4;
  }
  return EINVAL;
}

static int iotdb_json_number(iotdb_json_cursor_t *json, long *integer) {
  char const *start = json->ptr;
  bool whole = true;
  if (json->ptr < json->end && *json->ptr == '-')
    json->ptr++;

  if (json->ptr == json->end)
    return EINVAL;
  if (*json->ptr == '0') {
    json->ptr++;
    if (json->ptr < json->end && isdigit((unsigned char)*json->ptr))
      return EINVAL;
  } else if (*json->ptr >= '1' && *json->ptr <= '9') {
    while (json->ptr < json->end && isdigit((unsigned char)*json->ptr))
      json->ptr++;
  } else {
    return EINVAL;
  }

  if (json->ptr < json->end && *json->ptr == '.') {
    whole = false;
    json->ptr++;
    if (json->ptr == json->end || !isdigit((unsigned char)*json->ptr))
      return EINVAL;
    while (json->ptr < json->end && isdigit((unsigned char)*json->ptr))
      json->ptr++;
  }
  if (json->ptr < json->end && (*json->ptr == 'e' || *json->ptr == 'E')) {
    whole = false;
    json->ptr++;
    if (json->ptr < json->end && (*json->ptr == '+' || *json->ptr == '-'))
      json->ptr++;
    if (json->ptr == json->end || !isdigit((unsigned char)*json->ptr))
      return EINVAL;
    while (json->ptr < json->end && isdigit((unsigned char)*json->ptr))
      json->ptr++;
  }

  if (integer != NULL) {
    if (!whole || (size_t)(json->ptr - start) >= 64)
      return EINVAL;
    char number[64];
    size_t number_len = json->ptr - start;
    memcpy(number, start, number_len);
    number[number_len] = '\0';
    errno = 0;
    char *endptr = NULL;
    long value = strtol(number, &endptr, 10);
    if (errno != 0 || endptr != number + number_len)
      return EINVAL;
    *integer = value;
  }
  return 0;
}

static int iotdb_json_value(iotdb_json_cursor_t *json, unsigned depth) {
  if (depth > 64 || json->ptr == json->end)
    return EINVAL;

  if (*json->ptr == '"')
    return iotdb_json_parse_string(json, NULL);
  if (*json->ptr == '-' || isdigit((unsigned char)*json->ptr))
    return iotdb_json_number(json, NULL);
  if (json->end - json->ptr >= 4 && (memcmp(json->ptr, "true", 4) == 0 ||
                                     memcmp(json->ptr, "null", 4) == 0)) {
    json->ptr += 4;
    return 0;
  }
  if (json->end - json->ptr >= 5 && memcmp(json->ptr, "false", 5) == 0) {
    json->ptr += 5;
    return 0;
  }

  char close;
  if (*json->ptr == '{')
    close = '}';
  else if (*json->ptr == '[')
    close = ']';
  else
    return EINVAL;
  json->ptr++;
  iotdb_json_skip_space(json);
  if (json->ptr < json->end && *json->ptr == close) {
    json->ptr++;
    return 0;
  }

  while (json->ptr < json->end) {
    if (close == '}') {
      int status = iotdb_json_parse_string(json, NULL);
      if (status != 0)
        return status;
      iotdb_json_skip_space(json);
      if (json->ptr == json->end || *json->ptr != ':')
        return EINVAL;
      json->ptr++;
      iotdb_json_skip_space(json);
    }

    int status = iotdb_json_value(json, depth + 1);
    if (status != 0)
      return status;
    iotdb_json_skip_space(json);
    if (json->ptr < json->end && *json->ptr == close) {
      json->ptr++;
      return 0;
    }
    if (json->ptr == json->end || *json->ptr != ',')
      return EINVAL;
    json->ptr++;
    iotdb_json_skip_space(json);
  }
  return EINVAL;
}

static int iotdb_response_code(char const *body, size_t body_len, long *code) {
  if (body == NULL || body_len == 0)
    return ENOENT;

  iotdb_json_cursor_t json = {.ptr = body, .end = body + body_len};
  iotdb_json_skip_space(&json);
  if (json.ptr == json.end || *json.ptr++ != '{')
    return EINVAL;

  bool have_code = false;
  long value = 0;
  iotdb_json_skip_space(&json);
  while (json.ptr < json.end && *json.ptr != '}') {
    bool is_code = false;
    int status = iotdb_json_parse_string(&json, &is_code);
    if (status != 0)
      return status;
    iotdb_json_skip_space(&json);
    if (json.ptr == json.end || *json.ptr++ != ':')
      return EINVAL;
    iotdb_json_skip_space(&json);

    if (is_code) {
      if (have_code)
        return EINVAL;
      status = iotdb_json_number(&json, &value);
      if (status != 0)
        return status;
      have_code = true;
    } else {
      status = iotdb_json_value(&json, 1);
      if (status != 0)
        return status;
    }

    iotdb_json_skip_space(&json);
    if (json.ptr < json.end && *json.ptr == ',') {
      json.ptr++;
      iotdb_json_skip_space(&json);
      if (json.ptr == json.end || *json.ptr == '}')
        return EINVAL;
      continue;
    }
    break;
  }
  if (json.ptr == json.end || *json.ptr++ != '}')
    return EINVAL;
  iotdb_json_skip_space(&json);
  if (json.ptr != json.end)
    return EINVAL;
  if (!have_code)
    return ENOENT;

  *code = value;
  return 0;
}

static int iotdb_field_type(metric_type_t type,
                            iotdb_field_type_t *field_type) {
  switch (type) {
  case METRIC_TYPE_COUNTER:
  case METRIC_TYPE_UP_DOWN:
    *field_type = IOTDB_FIELD_INT64;
    return 0;
  case METRIC_TYPE_GAUGE:
  case METRIC_TYPE_COUNTER_FP:
  case METRIC_TYPE_UP_DOWN_FP:
    *field_type = IOTDB_FIELD_DOUBLE;
    return 0;
  case METRIC_TYPE_UNTYPED:
    break;
  }

  return EINVAL;
}

static char const *iotdb_field_type_name(iotdb_field_type_t type) {
  return (type == IOTDB_FIELD_INT64) ? "INT64" : "DOUBLE";
}

static size_t iotdb_curl_write(char *ptr, size_t size, size_t nmemb,
                               void *userdata) {
  size_t len = size * nmemb;
  if (len == 0)
    return 0;

  strbuf_t *buf = userdata;
  if (len > IOTDB_RESPONSE_MAX_BYTES ||
      buf->pos > IOTDB_RESPONSE_MAX_BYTES - len)
    return 0;

  if (strbuf_printn(buf, ptr, len) != 0)
    return 0;

  return len;
}

static bool iotdb_loopback_host(char const *host) {
  if (strcasecmp(host, "localhost") == 0)
    return true;

  if (host[0] == '[') {
    size_t len = strlen(host);
    char address[INET6_ADDRSTRLEN];
    if (len < 3 || host[len - 1] != ']' || len - 2 >= sizeof(address))
      return false;
    sstrncpy(address, host + 1, len - 1);
    struct in6_addr ip;
    return inet_pton(AF_INET6, address, &ip) == 1 && IN6_IS_ADDR_LOOPBACK(&ip);
  }

  struct in_addr ip;
  return inet_pton(AF_INET, host, &ip) == 1 && (ntohl(ip.s_addr) >> 24) == 127;
}

static int iotdb_pin_localhost(iotdb_node_t *node, char const *authority,
                               size_t len) {
#if LIBCURL_VERSION_NUM >= 0x071503
  size_t host_len = strlen("localhost");
  char port[6] = "80";
  if (len > host_len) {
    if (authority[host_len] != ':')
      return EINVAL;
    size_t port_len = len - host_len - 1;
    if (port_len == 0 || port_len >= sizeof(port))
      return EINVAL;

    sstrncpy(port, authority + host_len + 1, port_len + 1);
    errno = 0;
    char *endptr = NULL;
    unsigned long value = strtoul(port, &endptr, 10);
    if (errno != 0 || endptr == port || *endptr != '\0' || value == 0 ||
        value > 65535)
      return EINVAL;
    ssnprintf(port, sizeof(port), "%lu", value);
  }

  char resolve[64];
  int written =
      ssnprintf(resolve, sizeof(resolve), "localhost:%s:127.0.0.1", port);
  if (written < 0 || (size_t)written >= sizeof(resolve))
    return ENOBUFS;

  struct curl_slist *tmp = curl_slist_append(node->resolve, resolve);
  if (tmp == NULL)
    return ENOMEM;
  node->resolve = tmp;
  return 0;
#else
  return EACCES;
#endif
}

static int iotdb_prepare_url(iotdb_node_t *node) {
  char *url = node->url;
  size_t url_len = strlen(url);
  while (url_len > 0 && url[url_len - 1] == '/')
    url[--url_len] = '\0';

  bool authenticated = node->user != NULL;
  bool http = strncasecmp(url, "http://", 7) == 0;
  if (!http && strncasecmp(url, "https://", 8) != 0)
    return EINVAL;

  char const *authority = url + (http ? 7 : 8);
  size_t len = strcspn(authority, "/");
  if (len == 0 || authority[len - 1] == ':' ||
      strcspn(authority, "@%\\ \t\r\n?#") < len)
    return EINVAL;

  char *host = NULL;
#if LIBCURL_VERSION_NUM >= 0x073e00
  /* libcurl 7.62.0 requires an explicit port after a bracketed address,
   * both when parsing the URL here and when sending the request. */
  if (authority[0] == '[' && authority[len - 1] == ']') {
    if (len > INET6_ADDRSTRLEN + 1)
      return EINVAL;
    char const *path = authority + len;
    char *with_port = ssnprintf_alloc("%.*s:%d%s", (int)(path - url), url,
                                      http ? 80 : 443, path);
    if (with_port == NULL)
      return ENOMEM;
    sfree(node->url);
    node->url = with_port;
  }

  CURLU *parsed = curl_url();
  if (parsed == NULL)
    return ENOMEM;

  /* Scheme validation above is independent of the build's TLS support. */
  CURLUcode result =
      curl_url_set(parsed, CURLUPART_URL, node->url,
                   CURLU_DISALLOW_USER | CURLU_NON_SUPPORT_SCHEME);
  if (result == CURLUE_OK)
    result = curl_url_get(parsed, CURLUPART_HOST, &host, 0);
  curl_url_cleanup(parsed);
  if (result != CURLUE_OK) {
    curl_free(host);
    return EINVAL;
  }
#else
  /* Older libcurl has no URL API. Accept a hostname or a bracketed IPv6
   * literal, optionally followed by a numeric port. */
  char host_buffer[256];
  if (len >= sizeof(host_buffer))
    return EINVAL;
  sstrncpy(host_buffer, authority, len + 1);
  host = host_buffer;
  char *port;
  if (host[0] == '[') {
    char *end = strchr(host, ']');
    if (end == NULL || (end[1] != '\0' && end[1] != ':'))
      return EINVAL;
    *end = '\0';
    struct in6_addr ip;
    if (inet_pton(AF_INET6, host + 1, &ip) != 1)
      return EINVAL;
    *end = ']';
    port = end[1] == ':' ? end + 1 : NULL;
  } else {
    port = strchr(host, ':');
    size_t host_len = port == NULL ? len : (size_t)(port - host);
    if (host_len == 0 || strcspn(host, "[]") < host_len)
      return EINVAL;
  }
  if (port != NULL) {
    *port++ = '\0';
    if (strspn(port, "0123456789") != strlen(port) ||
        strtoul(port, NULL, 10) > 65535)
      return EINVAL;
  }
#endif

  int status = 0;
  if (http && authenticated && strcasecmp(host, "localhost") == 0)
    status = iotdb_pin_localhost(node, authority, len);
  else if (http && authenticated && !iotdb_loopback_host(host))
    status = EACCES;
#if LIBCURL_VERSION_NUM >= 0x073e00
  curl_free(host);
#endif
  return status;
}

static long iotdb_timeout_ms(iotdb_node_t const *node) {
  if (node->timeout >= 0)
    return node->timeout;

  uint64_t ms = CDTIME_T_TO_MS(node->interval);
  if (ms == 0)
    return 1;
  return ms > LONG_MAX ? LONG_MAX : (long)ms;
}

static int iotdb_callback_init(iotdb_node_t *node) {
  if (node->curl != NULL)
    return 0;

  CURL *curl = curl_easy_init();
  if (curl == NULL) {
    ERROR("write_iotdb plugin: curl_easy_init failed.");
    return ENOMEM;
  }

  static char const *const header_strings[] = {
      "Content-Type: application/json",
      "Accept: application/json",
      "Expect:",
  };
  struct curl_slist *headers = NULL;
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(header_strings); i++) {
    struct curl_slist *tmp = curl_slist_append(headers, header_strings[i]);
    if (tmp == NULL) {
      ERROR("write_iotdb plugin: curl_slist_append failed.");
      curl_slist_free_all(headers);
      curl_easy_cleanup(curl);
      return ENOMEM;
    }
    headers = tmp;
  }

  if (node->user != NULL) {
#ifdef HAVE_CURLOPT_USERNAME
    curl_easy_setopt(curl, CURLOPT_USERNAME, node->user);
    curl_easy_setopt(curl, CURLOPT_PASSWORD,
                     (node->pass == NULL) ? "" : node->pass);
#else
    size_t credentials_size = strlen(node->user) + 2;
    if (node->pass != NULL)
      credentials_size += strlen(node->pass);

    node->credentials = malloc(credentials_size);
    if (node->credentials == NULL) {
      ERROR("write_iotdb plugin: malloc failed.");
      curl_slist_free_all(headers);
      curl_easy_cleanup(curl);
      return ENOMEM;
    }
    ssnprintf(node->credentials, credentials_size, "%s:%s", node->user,
              (node->pass == NULL) ? "" : node->pass);
    curl_easy_setopt(curl, CURLOPT_USERPWD, node->credentials);
#endif
    curl_easy_setopt(curl, CURLOPT_HTTPAUTH, CURLAUTH_BASIC);
    /* Keep authenticated loopback HTTP requests off environment proxies. */
    if (strncasecmp(node->url, "http://", 7) == 0)
      curl_easy_setopt(curl, CURLOPT_PROXY, "");
  }

#if LIBCURL_VERSION_NUM >= 0x071503
  if (node->resolve != NULL)
    curl_easy_setopt(curl, CURLOPT_RESOLVE, node->resolve);
#endif

  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(curl, CURLOPT_USERAGENT, COLLECTD_USERAGENT);

  long timeout_ms = iotdb_timeout_ms(node);
#ifdef HAVE_CURLOPT_TIMEOUT_MS
  curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, timeout_ms);
#else
  curl_easy_setopt(curl, CURLOPT_TIMEOUT,
                   timeout_ms / 1000 + (timeout_ms % 1000 != 0));
#endif

  curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER,
                   (long)(node->verify_peer ? 1 : 0));
  curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST,
                   (long)(node->verify_host ? 2 : 0));
  if (node->cacert != NULL)
    curl_easy_setopt(curl, CURLOPT_CAINFO, node->cacert);
  if (node->capath != NULL)
    curl_easy_setopt(curl, CURLOPT_CAPATH, node->capath);

  curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
  curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, node->curl_errbuf);

  node->headers = headers;
  node->curl = curl;
  return 0;
}

static int iotdb_http_post(iotdb_node_t *node, char const *path,
                           char const *body, char *errbuf, size_t errbuf_size) {
  int status = iotdb_callback_init(node);
  if (status != 0) {
    if (errbuf_size > 0)
      ssnprintf(errbuf, errbuf_size, "%s", STRERROR(status));
    return status;
  }

  strbuf_t url = STRBUF_CREATE;
  if (strbuf_print(&url, node->url) != 0 || strbuf_print(&url, path) != 0) {
    STRBUF_DESTROY(url);
    if (errbuf_size > 0)
      ssnprintf(errbuf, errbuf_size, "out of memory");
    return ENOMEM;
  }

  strbuf_t response = STRBUF_CREATE;
  node->curl_errbuf[0] = '\0';

  curl_easy_setopt(node->curl, CURLOPT_URL, url.ptr);
  curl_easy_setopt(node->curl, CURLOPT_POST, 1L);
  curl_easy_setopt(node->curl, CURLOPT_POSTFIELDS, body);
  curl_easy_setopt(node->curl, CURLOPT_POSTFIELDSIZE, (long)strlen(body));
  curl_easy_setopt(node->curl, CURLOPT_WRITEFUNCTION, iotdb_curl_write);
  curl_easy_setopt(node->curl, CURLOPT_WRITEDATA, &response);

  CURLcode curl_status = curl_easy_perform(node->curl);
  long http_code = 0;
  curl_easy_getinfo(node->curl, CURLINFO_RESPONSE_CODE, &http_code);

  status = 0;
  if (curl_status != CURLE_OK) {
    if (errbuf_size > 0)
      ssnprintf(errbuf, errbuf_size, "curl error %d: %s", (int)curl_status,
                node->curl_errbuf);
    status = EIO;
  } else if (http_code < 200 || http_code >= 300) {
    if (errbuf_size > 0)
      ssnprintf(errbuf, errbuf_size, "HTTP status %ld: %.512s", http_code,
                (response.ptr == NULL) ? "" : response.ptr);
    status = EIO;
  } else {
    long code = 0;
    if (iotdb_response_code(response.ptr, response.pos, &code) != 0) {
      if (errbuf_size > 0)
        ssnprintf(errbuf, errbuf_size, "missing or invalid status code: %.512s",
                  (response.ptr == NULL) ? "" : response.ptr);
      status = EIO;
    } else if (code != 0 && code != 200) {
      if (errbuf_size > 0)
        ssnprintf(errbuf, errbuf_size, "IoTDB error %ld: %.512s", code,
                  (response.ptr == NULL) ? "" : response.ptr);
      status = EIO;
    }
  }

  if (status == 0) {
    DEBUG("write_iotdb plugin: %s succeeded: %.512s", path,
          (response.ptr == NULL) ? "" : response.ptr);
  }

  STRBUF_DESTROY(response);
  STRBUF_DESTROY(url);
  return status;
}

static iotdb_table_t *iotdb_find_table(iotdb_node_t *node, char const *name) {
  for (size_t i = 0; i < node->tables_num; i++) {
    if (strcmp(node->tables[i].name, name) == 0)
      return node->tables + i;
  }

  return NULL;
}

static void iotdb_row_reset(iotdb_row_t *row) {
  sfree(row->host);
  sfree(row->resource);
  sfree(row->labels);
}

static void iotdb_table_clear_rows(iotdb_table_t *table) {
  for (size_t i = 0; i < table->rows_num; i++)
    iotdb_row_reset(table->rows + i);
  table->rows_num = 0;
}

static iotdb_table_t *iotdb_get_table(iotdb_node_t *node, char const *family,
                                      iotdb_field_type_t field_type,
                                      int *status) {
  strbuf_t table_name = STRBUF_CREATE;
  *status = iotdb_format_table_name(&table_name, node->table_prefix, family);
  if (*status != 0) {
    STRBUF_DESTROY(table_name);
    return NULL;
  }

  iotdb_table_t *table = iotdb_find_table(node, table_name.ptr);
  if (table != NULL) {
    if (table->field_type != field_type) {
      ERROR("write_iotdb plugin: Metric family \"%s\" changed its type; "
            "refusing to write to table \"%s\".",
            family, table->name);
      *status = EINVAL;
      STRBUF_DESTROY(table_name);
      return NULL;
    }

    STRBUF_DESTROY(table_name);
    return table;
  }

  iotdb_table_t *tmp =
      realloc(node->tables, sizeof(*node->tables) * (node->tables_num + 1));
  if (tmp == NULL) {
    *status = ENOMEM;
    STRBUF_DESTROY(table_name);
    return NULL;
  }
  node->tables = tmp;

  table = node->tables + node->tables_num;
  memset(table, 0, sizeof(*table));
  table->name = sstrdup(table_name.ptr);
  if (table->name == NULL) {
    *status = ENOMEM;
    STRBUF_DESTROY(table_name);
    return NULL;
  }
  table->field_type = field_type;
  node->tables_num++;

  STRBUF_DESTROY(table_name);
  *status = 0;
  return table;
}

static int iotdb_table_append(iotdb_table_t *table, iotdb_row_t row) {
  if (table->rows_num == table->rows_cap) {
    size_t new_cap = (table->rows_cap == 0) ? 64 : table->rows_cap * 2;
    iotdb_row_t *tmp = realloc(table->rows, sizeof(*table->rows) * new_cap);
    if (tmp == NULL)
      return ENOMEM;
    table->rows = tmp;
    table->rows_cap = new_cap;
  }

  table->rows[table->rows_num] = row;
  table->rows_num++;
  return 0;
}

static int iotdb_create_table(iotdb_node_t *node, iotdb_table_t *table) {
  strbuf_t sql = STRBUF_CREATE;
  int status = strbuf_printf(
      &sql,
      "CREATE TABLE IF NOT EXISTS %s (time TIMESTAMP TIME, host STRING TAG, "
      "resource STRING TAG, labels STRING TAG, value %s FIELD)",
      table->name, iotdb_field_type_name(table->field_type));
  if (status != 0) {
    STRBUF_DESTROY(sql);
    return status;
  }

  strbuf_t body = STRBUF_CREATE;
  if (strbuf_print(&body, "{\"database\":") != 0) {
    STRBUF_DESTROY(sql);
    STRBUF_DESTROY(body);
    return ENOMEM;
  }
  status = iotdb_json_string(&body, node->database);
  if (status == 0 && strbuf_print(&body, ",\"sql\":") == 0)
    status = iotdb_json_string(&body, sql.ptr);
  if (status == 0)
    status = strbuf_print(&body, "}");

  if (status == 0) {
    char errbuf[512] = {0};
    status =
        node->post(node, IOTDB_NONQUERY_PATH, body.ptr, errbuf, sizeof(errbuf));
    if (status != 0)
      ERROR("write_iotdb plugin: Creating table \"%s\" failed: %s", table->name,
            errbuf);
  }

  STRBUF_DESTROY(body);
  STRBUF_DESTROY(sql);
  return status;
}

static int iotdb_ensure_table_created(iotdb_node_t *node,
                                      iotdb_table_t *table) {
  if (!node->create_tables || table->created)
    return 0;

  int status = iotdb_create_table(node, table);
  if (status == 0)
    table->created = true;
  return status;
}

static int iotdb_build_insert_body(strbuf_t *body, iotdb_node_t *node,
                                   iotdb_table_t *table) {
  if (strbuf_print(body, "{\"database\":") != 0)
    return ENOMEM;
  int status = iotdb_json_string(body, node->database);
  if (status != 0)
    return status;

  if (strbuf_print(body, ",\"table\":") != 0)
    return ENOMEM;
  status = iotdb_json_string(body, table->name);
  if (status != 0)
    return status;

  status = strbuf_print(
      body, ",\"column_names\":[\"host\",\"resource\",\"labels\",\"value\"],"
            "\"column_categories\":[\"TAG\",\"TAG\",\"TAG\",\"FIELD\"],"
            "\"data_types\":[\"STRING\",\"STRING\",\"STRING\",");
  if (status != 0)
    return status;

  status = strbuf_printf(body, "\"%s\"],\"timestamps\":[",
                         iotdb_field_type_name(table->field_type));
  if (status != 0)
    return status;

  for (size_t i = 0; i < table->rows_num; i++) {
    if (i != 0 && strbuf_print(body, ",") != 0)
      return ENOMEM;
    status = strbuf_printf(body, "%" PRIu64, table->rows[i].timestamp);
    if (status != 0)
      return status;
  }

  if (strbuf_print(body, "],\"values\":[") != 0)
    return ENOMEM;

  for (size_t i = 0; i < table->rows_num; i++) {
    iotdb_row_t const *row = table->rows + i;

    if (i != 0 && strbuf_print(body, ",") != 0)
      return ENOMEM;
    if (strbuf_print(body, "[") != 0)
      return ENOMEM;

    status = iotdb_json_string(body, row->host);
    if (status != 0)
      return status;
    if (strbuf_print(body, ",") != 0)
      return ENOMEM;
    status = iotdb_json_string(body, row->resource);
    if (status != 0)
      return status;
    if (strbuf_print(body, ",") != 0)
      return ENOMEM;
    status = iotdb_json_string(body, row->labels);
    if (status != 0)
      return status;
    if (strbuf_print(body, ",") != 0)
      return ENOMEM;

    if (table->field_type == IOTDB_FIELD_INT64)
      status = strbuf_printf(body, "%" PRId64, row->value.i);
    else
      status = strbuf_printf(body, GAUGE_FORMAT, row->value.d);
    if (status != 0)
      return status;

    if (strbuf_print(body, "]") != 0)
      return ENOMEM;
  }

  return strbuf_print(body, "]}");
}

static int iotdb_flush_table_locked(iotdb_node_t *node, iotdb_table_t *table) {
  if (table->rows_num == 0)
    return 0;

  int status = iotdb_ensure_table_created(node, table);
  if (status != 0)
    return status;

  strbuf_t body = STRBUF_CREATE;
  status = iotdb_build_insert_body(&body, node, table);
  if (status == 0) {
    char errbuf[512] = {0};
    status =
        node->post(node, IOTDB_INSERT_PATH, body.ptr, errbuf, sizeof(errbuf));
    if (status != 0)
      ERROR("write_iotdb plugin: Writing %zu row(s) to table \"%s\" failed: %s",
            table->rows_num, table->name, errbuf);
  } else {
    ERROR("write_iotdb plugin: Building request for table \"%s\" failed: %s",
          table->name, STRERROR(status));
  }

  if (status == 0) {
    size_t sent = table->rows_num;
    iotdb_table_clear_rows(table);
    node->buffered_rows -= sent;
  }

  STRBUF_DESTROY(body);
  return status;
}

static int iotdb_flush_locked(iotdb_node_t *node, cdtime_t timeout) {
  if (node->buffered_rows == 0)
    return 0;

  if (timeout > 0 && node->buffer_init_time + timeout > cdtime())
    return 0;

  int overall_status = 0;
  for (size_t i = 0; i < node->tables_num; i++) {
    iotdb_table_t *table = node->tables + i;
    if (table->rows_num == 0)
      continue;

    int status = iotdb_flush_table_locked(node, table);
    if (status != 0 && overall_status == 0)
      overall_status = status;
  }

  node->buffer_init_time = cdtime();
  return overall_status;
}

static int iotdb_write_locked(iotdb_node_t *node, metric_family_t const *fam) {
  if (fam->name == NULL || fam->name[0] == '\0')
    return EINVAL;
  if (fam->metric.num == 0)
    return 0;

  iotdb_field_type_t field_type;
  int status = iotdb_field_type(fam->type, &field_type);
  if (status != 0) {
    ERROR("write_iotdb plugin: Metric family \"%s\" has an unsupported metric "
          "type %d.",
          fam->name, (int)fam->type);
    return status;
  }

  iotdb_table_t *table = iotdb_get_table(node, fam->name, field_type, &status);
  if (table == NULL)
    return status;

  strbuf_t resource = STRBUF_CREATE;
  status = iotdb_format_labels(&resource, fam->resource, "host.name");
  if (status != 0) {
    STRBUF_DESTROY(resource);
    return status;
  }

  char const *host = label_set_get(fam->resource, "host.name");
  if (host == NULL)
    host = "";

  bool blocked = false;
  size_t dropped = 0;
  int last_status = 0;

  if (table->rows_num >= node->batch_size) {
    last_status = iotdb_flush_table_locked(node, table);
    if (last_status != 0)
      blocked = true;
  }

  for (size_t i = 0; i < fam->metric.num; i++) {
    metric_t const *m = fam->metric.ptr + i;

    iotdb_row_t row = {
        .timestamp = iotdb_timestamp(m->time, node->time_precision),
    };

    switch (fam->type) {
    case METRIC_TYPE_GAUGE:
      if (!isfinite(m->value.gauge))
        continue;
      row.value.d = m->value.gauge;
      break;
    case METRIC_TYPE_UP_DOWN_FP:
      if (!isfinite(m->value.up_down_fp))
        continue;
      row.value.d = m->value.up_down_fp;
      break;
    case METRIC_TYPE_COUNTER_FP:
      if (!isfinite(m->value.counter_fp))
        continue;
      row.value.d = m->value.counter_fp;
      break;
    case METRIC_TYPE_UP_DOWN:
      row.value.i = m->value.up_down;
      break;
    case METRIC_TYPE_COUNTER:
      if (m->value.counter > (uint64_t)INT64_MAX) {
        if (!table->warned_counter_clip) {
          WARNING("write_iotdb plugin: A counter value of metric family "
                  "\"%s\" exceeds the INT64 range; clamping it to INT64_MAX.",
                  fam->name);
          table->warned_counter_clip = true;
        }
        row.value.i = INT64_MAX;
      } else {
        row.value.i = (int64_t)m->value.counter;
      }
      break;
    case METRIC_TYPE_UNTYPED:
      continue;
    }

    if (blocked) {
      dropped++;
      continue;
    }

    strbuf_t labels = STRBUF_CREATE;
    status = iotdb_format_labels(&labels, m->label, NULL);
    if (status != 0) {
      STRBUF_DESTROY(labels);
      STRBUF_DESTROY(resource);
      return status;
    }

    row.host = sstrdup(host);
    row.resource = sstrdup(resource.ptr);
    row.labels = sstrdup(labels.ptr);
    STRBUF_DESTROY(labels);

    if (row.host == NULL || row.resource == NULL || row.labels == NULL) {
      iotdb_row_reset(&row);
      STRBUF_DESTROY(resource);
      return ENOMEM;
    }

    status = iotdb_table_append(table, row);
    if (status != 0) {
      iotdb_row_reset(&row);
      STRBUF_DESTROY(resource);
      return status;
    }

    if (node->buffered_rows == 0)
      node->buffer_init_time = cdtime();
    node->buffered_rows++;

    if (table->rows_num >= node->batch_size) {
      last_status = iotdb_flush_table_locked(node, table);
      if (last_status != 0)
        blocked = true;
    }
  }

  if (table->rows_num > 0 && !table->created && last_status == 0)
    last_status = iotdb_ensure_table_created(node, table);

  if (dropped > 0) {
    table->dropped_metrics += dropped;
    WARNING("write_iotdb plugin: Dropped %zu new metric(s) for table \"%s\" "
            "because its buffered batch of %zu row(s) is awaiting a successful "
            "retry; %" PRIu64 " metric(s) dropped in total.",
            dropped, table->name, table->rows_num, table->dropped_metrics);
  }

  STRBUF_DESTROY(resource);
  return last_status;
}

static int iotdb_write(metric_family_t const *fam, user_data_t *user_data) {
  if (fam == NULL || user_data == NULL || user_data->data == NULL)
    return EINVAL;

  iotdb_node_t *node = user_data->data;
  pthread_mutex_lock(&node->lock);
  int status = iotdb_write_locked(node, fam);
  pthread_mutex_unlock(&node->lock);
  return status;
}

static int iotdb_flush(cdtime_t timeout,
                       __attribute__((unused)) char const *identifier,
                       user_data_t *user_data) {
  if (user_data == NULL || user_data->data == NULL)
    return EINVAL;

  iotdb_node_t *node = user_data->data;
  pthread_mutex_lock(&node->lock);
  int status = iotdb_flush_locked(node, timeout);
  pthread_mutex_unlock(&node->lock);
  return status;
}

static void *iotdb_flush_thread(void *arg) {
  iotdb_node_t *node = arg;

  pthread_mutex_lock(&node->flush_lock);
  for (;;) {
    while (!node->flush_stop && !node->flush_requested)
      pthread_cond_wait(&node->flush_cond, &node->flush_lock);

    if (node->flush_stop)
      break;

    node->flush_requested = false;
    pthread_mutex_unlock(&node->flush_lock);

    user_data_t user_data = {.data = node};
    (void)iotdb_flush(node->flush_timeout, NULL, &user_data);

    pthread_mutex_lock(&node->flush_lock);
  }
  pthread_mutex_unlock(&node->flush_lock);
  return NULL;
}

static int iotdb_start_flush_thread(iotdb_node_t *node) {
  if (node->flush_thread_started)
    return 0;

  pthread_mutex_lock(&node->flush_lock);
  node->flush_stop = false;
  node->flush_requested = false;
  pthread_mutex_unlock(&node->flush_lock);

  int status =
      pthread_create(&node->flush_thread, NULL, iotdb_flush_thread, node);
  if (status != 0) {
    ERROR("write_iotdb plugin: pthread_create failed for node \"%s\": %s",
          node->name, STRERROR(status));
    return status;
  }

  node->flush_thread_started = true;
  return 0;
}

static void iotdb_stop_flush_thread(iotdb_node_t *node) {
  if (!node->flush_thread_started)
    return;

  pthread_mutex_lock(&node->flush_lock);
  node->flush_stop = true;
  pthread_cond_signal(&node->flush_cond);
  pthread_mutex_unlock(&node->flush_lock);

  int status = pthread_join(node->flush_thread, NULL);
  if (status != 0) {
    ERROR("write_iotdb plugin: pthread_join failed for node \"%s\": %s",
          node->name, STRERROR(status));
  }

  node->flush_thread_started = false;
  node->flush_stop = false;
  node->flush_requested = false;
}

static int iotdb_start_flush_threads(void) {
  for (size_t i = 0; i < iotdb_configured_nodes_num; i++) {
    int status = iotdb_start_flush_thread(iotdb_configured_nodes[i]);
    if (status != 0) {
      for (size_t j = 0; j < i; j++)
        iotdb_stop_flush_thread(iotdb_configured_nodes[j]);
      return status;
    }
  }

  return 0;
}

static void iotdb_stop_flush_threads(void) {
  for (size_t i = 0; i < iotdb_configured_nodes_num; i++)
    iotdb_stop_flush_thread(iotdb_configured_nodes[i]);
}

static int iotdb_periodic_flush(user_data_t *user_data) {
  if (user_data == NULL || user_data->data == NULL)
    return EINVAL;

  iotdb_node_t *node = user_data->data;
  /* Hand the scheduled flush to the node's worker thread. Network I/O must
   * not occupy collectd's shared read workers. */
  pthread_mutex_lock(&node->flush_lock);
  node->flush_requested = true;
  pthread_cond_signal(&node->flush_cond);
  pthread_mutex_unlock(&node->flush_lock);
  return 0;
}

static void iotdb_node_destroy(iotdb_node_t *node) {
  if (node == NULL)
    return;

  for (size_t i = 0; i < node->tables_num; i++) {
    iotdb_table_t *table = node->tables + i;
    iotdb_table_clear_rows(table);
    sfree(table->rows);
    sfree(table->name);
  }
  sfree(node->tables);

  if (node->curl != NULL)
    curl_easy_cleanup(node->curl);
  if (node->headers != NULL)
    curl_slist_free_all(node->headers);
  if (node->resolve != NULL)
    curl_slist_free_all(node->resolve);

  sfree(node->credentials);
  sfree(node->url);
  sfree(node->database);
  sfree(node->user);
  sfree(node->pass);
  sfree(node->cacert);
  sfree(node->capath);
  sfree(node->table_prefix);

  pthread_cond_destroy(&node->flush_cond);
  pthread_mutex_destroy(&node->flush_lock);
  pthread_mutex_destroy(&node->lock);
  sfree(node);
}

static void iotdb_node_free(void *data) {
  iotdb_node_t *node = data;
  if (node == NULL)
    return;

  pthread_mutex_lock(&node->lock);
  bool last = --node->reference_count == 0;
  pthread_mutex_unlock(&node->lock);
  if (last)
    iotdb_node_destroy(node);
}

static int iotdb_callback_name(char *buffer, size_t buffer_size,
                               char const *node_name) {
  int written = ssnprintf(buffer, buffer_size, "write_iotdb/%s", node_name);
  if (written < 0 || (size_t)written >= buffer_size)
    return ENOBUFS;
  return 0;
}

static void iotdb_unregister_callbacks(char const *callback_name) {
  int status = plugin_unregister_flush(callback_name);
  if (status != 0) {
    DEBUG("write_iotdb plugin: plugin_unregister_flush(\"%s\") returned %d.",
          callback_name, status);
  }

  status = plugin_unregister_write(callback_name);
  if (status != 0) {
    DEBUG("write_iotdb plugin: plugin_unregister_write(\"%s\") returned %d.",
          callback_name, status);
  }
}

static bool iotdb_registry_contains(char const *name) {
  for (size_t i = 0; i < iotdb_configured_nodes_num; i++) {
    if (strcasecmp(iotdb_configured_nodes[i]->name, name) == 0)
      return true;
  }

  return false;
}

static void iotdb_registry_clear(void) {
  for (size_t i = 0; i < iotdb_configured_nodes_num; i++)
    iotdb_node_free(iotdb_configured_nodes[i]);
  sfree(iotdb_configured_nodes);
  iotdb_configured_nodes_num = 0;
}

static void iotdb_unregister_all_nodes(void) {
  for (size_t i = 0; i < iotdb_configured_nodes_num; i++) {
    iotdb_stop_flush_thread(iotdb_configured_nodes[i]);

    char callback_name[IOTDB_CALLBACK_NAME_LEN];
    if (iotdb_callback_name(callback_name, sizeof(callback_name),
                            iotdb_configured_nodes[i]->name) != 0)
      continue;
    plugin_unregister_read(callback_name);
    iotdb_unregister_callbacks(callback_name);
  }
  iotdb_registry_clear();
}

static int iotdb_register_node(iotdb_node_t *node, char const *callback_name,
                               cdtime_t flush_interval) {
  node->reference_count = 1; /* Reference held by the config callback. */
  user_data_t user_data = {
      .data = node,
      .free_func = iotdb_node_free,
  };

  node->reference_count++;
  int status = plugin_register_write(callback_name, iotdb_write, &user_data);
  if (status != 0) {
    ERROR("write_iotdb plugin: plugin_register_write failed: %s",
          STRERROR(status));
    iotdb_node_free(node);
    return status;
  }

  node->reference_count++;
  status = plugin_register_flush(callback_name, iotdb_flush, &user_data);
  if (status != 0) {
    ERROR("write_iotdb plugin: plugin_register_flush failed: %s",
          STRERROR(status));
    plugin_unregister_write(callback_name);
    iotdb_node_free(node);
    return status;
  }

  node->reference_count++;
  status = plugin_register_complex_read("write_iotdb", callback_name,
                                        iotdb_periodic_flush, flush_interval,
                                        &user_data);
  if (status != 0) {
    ERROR("write_iotdb plugin: plugin_register_complex_read failed: %d",
          status);
    iotdb_unregister_callbacks(callback_name);
    iotdb_node_free(node);
    return status;
  }

  /* Transfer the configuration reference to the registry. */
  iotdb_configured_nodes[iotdb_configured_nodes_num++] = node;
  return 0;
}

static int iotdb_config_node(oconfig_item_t *ci, char const *name,
                             cdtime_t flush_interval) {
  iotdb_node_t *node = calloc(1, sizeof(*node));
  if (node == NULL)
    return ENOMEM;

  node->verify_peer = true;
  node->verify_host = true;
  node->create_tables = true;
  node->batch_size = IOTDB_DEFAULT_BATCH_SIZE;
  node->timeout = -1;
  /* The writer runs in the producer's context. Capture our interval here. */
  node->interval = plugin_get_interval();
  node->flush_timeout = plugin_get_ctx().flush_timeout;
  if (pthread_mutex_init(&node->lock, NULL) != 0) {
    sfree(node);
    return ENOMEM;
  }
  if (pthread_mutex_init(&node->flush_lock, NULL) != 0) {
    pthread_mutex_destroy(&node->lock);
    sfree(node);
    return ENOMEM;
  }
  if (pthread_cond_init(&node->flush_cond, NULL) != 0) {
    pthread_mutex_destroy(&node->flush_lock);
    pthread_mutex_destroy(&node->lock);
    sfree(node);
    return ENOMEM;
  }

  sstrncpy(node->name, name, sizeof(node->name));
  if (node->name[0] == '\0') {
    ERROR("write_iotdb plugin: Node name must not be empty.");
    iotdb_node_destroy(node);
    return EINVAL;
  }

  int status = 0;

  for (int i = 0; i < ci->children_num; i++) {
    oconfig_item_t *child = ci->children + i;

    if (strcasecmp("URL", child->key) == 0) {
      status = cf_util_get_string(child, &node->url);
    } else if (strcasecmp("Database", child->key) == 0) {
      status = cf_util_get_string(child, &node->database);
    } else if (strcasecmp("User", child->key) == 0) {
      status = cf_util_get_string(child, &node->user);
    } else if (strcasecmp("Password", child->key) == 0) {
      status = cf_util_get_string(child, &node->pass);
    } else if (strcasecmp("VerifyPeer", child->key) == 0) {
      status = cf_util_get_boolean(child, &node->verify_peer);
    } else if (strcasecmp("VerifyHost", child->key) == 0) {
      status = cf_util_get_boolean(child, &node->verify_host);
    } else if (strcasecmp("CACert", child->key) == 0) {
      status = cf_util_get_string(child, &node->cacert);
    } else if (strcasecmp("CAPath", child->key) == 0) {
      status = cf_util_get_string(child, &node->capath);
    } else if (strcasecmp("Timeout", child->key) == 0) {
      status = cf_util_get_int(child, &node->timeout);
      if (status == 0 && node->timeout < 0) {
        ERROR("write_iotdb plugin: Timeout must not be negative.");
        status = EINVAL;
      }
    } else if (strcasecmp("TablePrefix", child->key) == 0) {
      status = cf_util_get_string(child, &node->table_prefix);
    } else if (strcasecmp("CreateTables", child->key) == 0) {
      status = cf_util_get_boolean(child, &node->create_tables);
    } else if (strcasecmp("BatchSize", child->key) == 0) {
      int value = 0;
      status = cf_util_get_int(child, &value);
      if (status == 0 && value <= 0) {
        ERROR("write_iotdb plugin: BatchSize must be a positive integer.");
        status = EINVAL;
      }
      if (status == 0)
        node->batch_size = (size_t)value;
    } else if (strcasecmp("TimestampPrecision", child->key) == 0) {
      char value[8];
      status = cf_util_get_string_buffer(child, value, sizeof(value));
      if (status == 0) {
        status = iotdb_parse_time_precision(value, &node->time_precision);
        if (status == 0)
          node->time_precision_set = true;
        else
          ERROR("write_iotdb plugin: TimestampPrecision must be one of "
                "\"ms\", \"us\", or \"ns\".");
      }
    } else {
      WARNING("write_iotdb plugin: Ignoring unknown config option \"%s\".",
              child->key);
    }

    if (status != 0)
      break;
  }

  if (status == 0) {
    if (node->url == NULL) {
      ERROR("write_iotdb plugin: URL is required for node \"%s\".", node->name);
      status = EINVAL;
    } else {
      status = iotdb_prepare_url(node);
      if (status == EACCES)
        ERROR("write_iotdb plugin: Basic authentication requires HTTPS "
              "outside loopback for node \"%s\".",
              node->name);
      else if (status != 0)
        ERROR("write_iotdb plugin: Expected an HTTP or HTTPS URL without "
              "embedded credentials for node \"%s\".",
              node->name);
    }
  }
  if (status == 0 && (node->database == NULL || node->database[0] == '\0')) {
    ERROR("write_iotdb plugin: Database is required for node \"%s\".",
          node->name);
    status = EINVAL;
  }
  if (status == 0 && !node->time_precision_set) {
    ERROR("write_iotdb plugin: TimestampPrecision is required for node \"%s\".",
          node->name);
    status = EINVAL;
  }
  if (status == 0 && node->pass != NULL && node->user == NULL) {
    ERROR("write_iotdb plugin: Password requires User for node \"%s\".",
          node->name);
    status = EINVAL;
  }
  if (status == 0 && node->table_prefix == NULL) {
    node->table_prefix = sstrdup(IOTDB_DEFAULT_TABLE_PREFIX);
    if (node->table_prefix == NULL)
      status = ENOMEM;
  }

  if (status != 0) {
    iotdb_node_destroy(node);
    return status;
  }

  node->post = iotdb_http_post;

  iotdb_node_t **tmp = realloc(iotdb_configured_nodes,
                               (iotdb_configured_nodes_num + 1) * sizeof(*tmp));
  if (tmp == NULL) {
    iotdb_node_destroy(node);
    return ENOMEM;
  }
  iotdb_configured_nodes = tmp;

  char callback_name[IOTDB_CALLBACK_NAME_LEN];
  status =
      iotdb_callback_name(callback_name, sizeof(callback_name), node->name);
  if (status != 0) {
    iotdb_node_destroy(node);
    return status;
  }

  return iotdb_register_node(node, callback_name, flush_interval);
}

static int iotdb_config(oconfig_item_t *ci) {
  plugin_ctx_t ctx = plugin_get_ctx();
  cdtime_t flush_interval =
      ctx.flush_interval ? ctx.flush_interval : plugin_get_interval();
  /* We register our own periodic reader. Suppress the automatic one during
   * both flush registration and rollback. */
  ctx.flush_interval = 0;
  plugin_ctx_t saved = plugin_set_ctx(ctx);

  int status = 0;
  for (int i = 0; i < ci->children_num; i++) {
    oconfig_item_t *child = ci->children + i;

    if (strcasecmp("Node", child->key) != 0) {
      WARNING("write_iotdb plugin: Ignoring unknown config option \"%s\".",
              child->key);
      continue;
    }

    char name[DATA_MAX_NAME_LEN];
    status = cf_util_get_string_buffer(child, name, sizeof(name));
    if (status != 0)
      break;
    if (name[0] == '\0') {
      ERROR("write_iotdb plugin: Node name must not be empty.");
      status = EINVAL;
      break;
    }
    if (iotdb_registry_contains(name)) {
      ERROR("write_iotdb plugin: Duplicate Node name \"%s\".", name);
      status = EEXIST;
      break;
    }

    status = iotdb_config_node(child, name, flush_interval);
    if (status != 0)
      break;
  }

  if (status != 0)
    iotdb_unregister_all_nodes();
  plugin_set_ctx(saved);
  return status;
}

static int iotdb_shutdown(void) {
  iotdb_stop_flush_threads();

  int status = 0;
  for (size_t i = 0; i < iotdb_configured_nodes_num; i++) {
    iotdb_node_t *node = iotdb_configured_nodes[i];
    pthread_mutex_lock(&node->lock);
    int result = iotdb_flush_locked(node, 0);
    if (result != 0) {
      ERROR("write_iotdb plugin: Node \"%s\" has %zu unsent row(s) at "
            "shutdown.",
            node->name, node->buffered_rows);
      if (status == 0)
        status = result;
    }
    pthread_mutex_unlock(&node->lock);
  }
  iotdb_registry_clear();
  return status;
}

static int iotdb_init(void) {
  CURLcode status = curl_global_init(CURL_GLOBAL_DEFAULT);
  if (status != CURLE_OK) {
    ERROR("write_iotdb plugin: curl_global_init failed with status %d.",
          (int)status);
    return -1;
  }

  int thread_status = iotdb_start_flush_threads();
  if (thread_status != 0) {
    ERROR("write_iotdb plugin: Failed to start flush threads.");
    return -1;
  }

  return 0;
}

void module_register(void) {
  plugin_register_complex_config("write_iotdb", iotdb_config);
  plugin_register_init("write_iotdb", iotdb_init);
  plugin_register_shutdown("write_iotdb", iotdb_shutdown);
}
