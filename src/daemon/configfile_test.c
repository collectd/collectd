/**
 * collectd - src/daemon/configfile_test.c
 * Copyright (C) 2026       Florian octo Forster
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

#include "daemon/configfile.h"
#include "daemon/globals.h"
#include "daemon/resource.h"
#include "testing.h"
#include "utils/common/common.h"

static int write_config(char *path, char const *content) {
  int fd = mkstemp(path);
  if (fd < 0) {
    return errno;
  }

  size_t len = strlen(content);
  ssize_t status = write(fd, content, len);
  close(fd);
  if (status < 0 || (size_t)status != len) {
    unlink(path);
    return EIO;
  }
  return 0;
}

DEF_TEST(resource_attribute) {
  /* Keep the resource attributes independent of the environment. */
  unsetenv("OTEL_RESOURCE_ATTRIBUTES");
  unsetenv("OTEL_SERVICE_NAME");

  char path[] = "/tmp/collectd_configfile_test.XXXXXX";
  CHECK_ZERO(write_config(path, "TypesDB \"/dev/null\"\n"
                                "<Resource \"Host\">\n"
                                "  Attribute \"deployment.environment.name\" "
                                "\"production\"\n"
                                "  Attribute \"test.number\" 42\n"
                                "  Attribute \"test.boolean\" true\n"
                                "  Attribute \"service.name\" \"my-service\"\n"
                                "  Attribute \"test.overwrite\" \"first\"\n"
                                "  Attribute \"test.overwrite\" \"second\"\n"
                                "  Attribute \"test.delete\" \"value\"\n"
                                "  Attribute \"test.delete\" \"\"\n"
                                "  Attribute \"host.id\" \"\"\n"
                                "</Resource>\n"));

  /* The daemon reads the config file before it sets the hostname. */
  int status = cf_read(path);
  unlink(path);
  EXPECT_EQ_INT(0, status);

  /* The resource is empty until it is finalized. */
  EXPECT_EQ_INT(0, default_resource_attributes().num);

  hostname_set("example.com");
  CHECK_ZERO(resource_attributes_finalize());

  label_set_t resource = default_resource_attributes();
  EXPECT_EQ_STR("production",
                label_set_get(resource, "deployment.environment.name"));
  EXPECT_EQ_STR("42", label_set_get(resource, "test.number"));
  EXPECT_EQ_STR("true", label_set_get(resource, "test.boolean"));
  EXPECT_EQ_STR("my-service", label_set_get(resource, "service.name"));
  EXPECT_EQ_STR("second", label_set_get(resource, "test.overwrite"));
  EXPECT_EQ_STR(NULL, label_set_get(resource, "test.delete"));
  EXPECT_EQ_STR("example.com", label_set_get(resource, "host.name"));
  EXPECT_EQ_STR(NULL, label_set_get(resource, "host.id"));

  return 0;
}

/* Creates the file dir/name with one global option in it. */
static int write_option(char const *dir, char const *name, char const *option,
                        char const *value) {
  char path[PATH_MAX];
  ssnprintf(path, sizeof(path), "%s/%s", dir, name);

  FILE *fh = fopen(path, "w");
  if (fh == NULL) {
    return errno;
  }
  fprintf(fh, "TypesDB \"/dev/null\"\n%s \"%s\"\n", option, value);
  return (fclose(fh) == 0) ? 0 : errno;
}

static void remove_file(char const *dir, char const *name) {
  char path[PATH_MAX];
  ssnprintf(path, sizeof(path), "%s/%s", dir, name);
  unlink(path);
}

DEF_TEST(path_with_white_space) {
  char dir[] = "/tmp/collectd_configfile_test.XXXXXX";
  CHECK_NOT_NULL(mkdtemp(dir));
  CHECK_ZERO(write_option(dir, "my collectd.conf", "Hostname", "white-space"));

  char path[PATH_MAX];
  ssnprintf(path, sizeof(path), "%s/my collectd.conf", dir);
  int status = cf_read(path);

  /* Paths with escaped white space continue to work. */
  char escaped[PATH_MAX];
  ssnprintf(escaped, sizeof(escaped), "%s/my\\ collectd.conf", dir);
  int status_escaped = cf_read(escaped);

  remove_file(dir, "my collectd.conf");
  rmdir(dir);

  EXPECT_EQ_INT(0, status);
  EXPECT_EQ_INT(0, status_escaped);
  EXPECT_EQ_STR("white-space", global_option_get("Hostname"));

  return 0;
}

/* Reads the same two files by directory and by wildcard. */
DEF_TEST(directory_and_wildcard) {
  char const *suffixes[] = {"", "/*.conf"};

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(suffixes); i++) {
    CHECK_ZERO(global_option_set("Hostname", "unset", false));
    CHECK_ZERO(global_option_set("PIDFile", "unset", false));

    char dir[] = "/tmp/collectd_configfile_test.XXXXXX";
    CHECK_NOT_NULL(mkdtemp(dir));
    CHECK_ZERO(write_option(dir, "10 host.conf", "Hostname", "included"));
    CHECK_ZERO(write_option(dir, "20-(pid).conf", "PIDFile", "/included.pid"));

    char path[PATH_MAX];
    ssnprintf(path, sizeof(path), "%s%s", dir, suffixes[i]);
    int status = cf_read(path);

    remove_file(dir, "10 host.conf");
    remove_file(dir, "20-(pid).conf");
    rmdir(dir);

    EXPECT_EQ_INT(0, status);
    EXPECT_EQ_STR("included", global_option_get("Hostname"));
    EXPECT_EQ_STR("/included.pid", global_option_get("PIDFile"));
  }

  return 0;
}

int main(void) {
  RUN_TEST(resource_attribute);
  RUN_TEST(path_with_white_space);
  RUN_TEST(directory_and_wildcard);

  END_TEST;
}
