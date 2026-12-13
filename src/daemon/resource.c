/**
 * collectd - src/daemon/resource.c
 * Copyright (C) 2023       Florian octo Forster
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

#include "collectd.h"
#include "daemon/resource.h"

#include "utils/common/common.h"

#include <pthread.h>

/* Attributes from "Attribute" options, applied in order on top of the
 * defaults. An empty value removes the attribute. */
static label_pair_t *configured_attributes;
static size_t configured_attributes_num;
static bool resource_is_generic = false;

/* default_resource is empty until resource_attributes_finalize() builds it.
 * After that it is never modified again. */
static pthread_mutex_t default_resource_lock = PTHREAD_MUTEX_INITIALIZER;
static bool default_resource_finalized = false;
static label_set_t default_resource;

static void otel_service_name(void) {
  char *sn = getenv("OTEL_SERVICE_NAME");
  if (sn != NULL) {
    label_set_add(&default_resource, "service.name", sn);
    return;
  }

  strbuf_t buf = STRBUF_CREATE;
  strbuf_print(&buf, "unknown_service:" PACKAGE_NAME);
  label_set_add(&default_resource, "service.name", buf.ptr);
  STRBUF_DESTROY(buf);
}

static void otel_resource_attributes(void) {
  char *ra = getenv("OTEL_RESOURCE_ATTRIBUTES");
  if (ra == NULL) {
    return;
  }

  size_t tmp_sz = strlen(ra) + 1;
  char tmp[tmp_sz];
  sstrncpy(tmp, ra, sizeof(tmp));

  char *str = &tmp[0];
  char *saveptr = NULL;
  char *key;
  while ((key = strtok_r(str, ",", &saveptr)) != NULL) {
    str = NULL;
    char *value = strchr(key, '=');
    if (value == NULL) {
      continue;
    }
    *value = 0;
    value++;

    label_set_add(&default_resource, key, value);
  }
}

static void host_name(void) {
  if ((hostname_g != NULL) && (strlen(hostname_g) > 0)) {
    label_set_add(&default_resource, "host.name", hostname_g);
  }
}

static int machine_id(void) {
  char *files[] = {
      "/etc/machine-id",
      "/etc/hostid",
      "/var/lib/dbus/machine-id",
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(files); i++) {
    char *f = files[i];
    if (access(f, R_OK) != 0) {
      continue;
    }

    char buf[1024] = {0};
    ssize_t status = read_text_file_contents(f, buf, sizeof(buf));
    if (status <= 0) {
      NOTICE("machine_id: reading \"%s\" failed: %zd", f, status);
      continue;
    }
    strstripnewline(buf);

    label_set_add(&default_resource, "host.id", buf);
    return 0;
  }

  return ENOENT;
}

int resource_attributes_init(char const *type) {
  if (strcasecmp("Host", type) == 0) {
    resource_is_generic = false;
    return 0;
  } else if (strcasecmp("Generic", type) == 0) {
    resource_is_generic = true;
    return 0;
  }
  ERROR("resource: The resource type \"%s\" is unknown.", type);
  return ENOENT;
}

int resource_attribute_update(char const *key, char const *value) {
  if ((key == NULL) || (strlen(key) == 0)) {
    return EINVAL;
  }

  pthread_mutex_lock(&default_resource_lock);
  bool finalized = default_resource_finalized;
  pthread_mutex_unlock(&default_resource_lock);
  if (finalized) {
    ERROR("resource: Unable to set the \"%s\" attribute: the resource "
          "attributes have already been finalized.",
          key);
    return EBUSY;
  }

  label_pair_t *tmp =
      realloc(configured_attributes,
              sizeof(*configured_attributes) * (configured_attributes_num + 1));
  if (tmp == NULL) {
    return ENOMEM;
  }
  configured_attributes = tmp;

  label_pair_t attr = {
      .name = strdup(key),
      .value = strdup((value != NULL) ? value : ""),
  };
  if ((attr.name == NULL) || (attr.value == NULL)) {
    free(attr.name);
    free(attr.value);
    return ENOMEM;
  }

  configured_attributes[configured_attributes_num] = attr;
  configured_attributes_num++;
  return 0;
}

static void configured_attributes_reset(void) {
  for (size_t i = 0; i < configured_attributes_num; i++) {
    free(configured_attributes[i].name);
    free(configured_attributes[i].value);
  }
  sfree(configured_attributes);
  configured_attributes_num = 0;
}

int resource_attributes_finalize(void) {
  pthread_mutex_lock(&default_resource_lock);
  if (default_resource_finalized) {
    pthread_mutex_unlock(&default_resource_lock);
    return 0;
  }

  otel_service_name();
  otel_resource_attributes();
  if (!resource_is_generic) {
    host_name();
    machine_id();
  }

  int status = 0;
  for (size_t i = 0; i < configured_attributes_num; i++) {
    label_pair_t *attr = configured_attributes + i;
    status = label_set_update(&default_resource, attr->name, attr->value);
    if (status != 0) {
      ERROR("resource: Setting the \"%s\" attribute failed: %s", attr->name,
            STRERROR(status));
      break;
    }
  }
  configured_attributes_reset();

  if (status != 0) {
    label_set_reset(&default_resource);
  } else {
    default_resource_finalized = true;
  }
  pthread_mutex_unlock(&default_resource_lock);
  return status;
}

label_set_t default_resource_attributes(void) {
  pthread_mutex_lock(&default_resource_lock);
  label_set_t ret = default_resource;
  pthread_mutex_unlock(&default_resource_lock);
  return ret;
}
