/**
 * collectd - src/filecount_test.c
 * MIT License
 *
 * Copyright (C) 2026  Florian "octo" Forster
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
 *   Florian "octo" Forster <octo at collectd.org>
 **/

#include "filecount.c"
#include "testing.h"

static oconfig_item_t string_option(char *key, oconfig_value_t *value) {
  return (oconfig_item_t){
      .key = key,
      .values = value,
      .values_num = 1,
  };
}

static int config_dir(oconfig_item_t *options, int options_num) {
  oconfig_value_t path = {
      .type = OCONFIG_TYPE_STRING,
      .value.string = "/var/spool",
  };
  oconfig_item_t ci = string_option("Directory", &path);
  ci.children = options;
  ci.children_num = options_num;

  return fc_config_add_dir(&ci);
}

DEF_TEST(append_dir_default) {
  CHECK_ZERO(config_dir(NULL, 0));
  fc_directory_conf_t *dir = directories[directories_num - 1];
  dir->files_num = 3;
  dir->files_size = 4096;

  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));
  fc_append_dir(dir, fams);

  int64_t want[FAM_MAX] = {[FAM_COUNT] = 3, [FAM_SIZE] = 4096};
  for (size_t i = 0; i < FAM_MAX; i++) {
    EXPECT_EQ_INT(1, (int)fams[i].metric.num);
    metric_t const *m = fams[i].metric.ptr;
    EXPECT_EQ_INT(1, (int)m->label.num);
    EXPECT_EQ_STR("/var/spool", metric_label_get(m, "file.directory"));
    EXPECT_EQ_INT((int)want[i], (int)m->value.up_down);
    metric_family_metric_reset(&fams[i]);
  }

  return 0;
}

DEF_TEST(append_dir_labels) {
  oconfig_value_t first[] = {
      {.type = OCONFIG_TYPE_STRING, .value.string = "example.queue"},
      {.type = OCONFIG_TYPE_STRING, .value.string = "todo"},
  };
  oconfig_value_t second[] = {
      {.type = OCONFIG_TYPE_STRING, .value.string = "example.team"},
      {.type = OCONFIG_TYPE_STRING, .value.string = "mail"},
  };
  oconfig_item_t options[] = {
      {.key = "Label", .values = first, .values_num = 2},
      {.key = "Label", .values = second, .values_num = 2},
  };
  CHECK_ZERO(config_dir(options, STATIC_ARRAY_SIZE(options)));

  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));
  fc_append_dir(directories[directories_num - 1], fams);

  for (size_t i = 0; i < FAM_MAX; i++) {
    EXPECT_EQ_INT(1, (int)fams[i].metric.num);
    metric_t const *m = fams[i].metric.ptr;
    EXPECT_EQ_INT(3, (int)m->label.num);
    EXPECT_EQ_STR("/var/spool", metric_label_get(m, "file.directory"));
    EXPECT_EQ_STR("todo", metric_label_get(m, "example.queue"));
    EXPECT_EQ_STR("mail", metric_label_get(m, "example.team"));
    metric_family_metric_reset(&fams[i]);
  }

  return 0;
}

DEF_TEST(config_dir_rejects_duplicate_label) {
  oconfig_value_t values[] = {
      {.type = OCONFIG_TYPE_STRING, .value.string = "file.directory"},
      {.type = OCONFIG_TYPE_STRING, .value.string = "/elsewhere"},
  };
  oconfig_item_t option = {.key = "Label", .values = values, .values_num = 2};

  size_t want = directories_num;
  EXPECT_EQ_INT(-1, config_dir(&option, 1));
  EXPECT_EQ_INT((int)want, (int)directories_num);

  return 0;
}

DEF_TEST(config_fails_on_invalid_option) {
  oconfig_value_t path = {
      .type = OCONFIG_TYPE_STRING,
      .value.string = "/var/spool",
  };
  oconfig_value_t value = {.type = OCONFIG_TYPE_STRING, .value.string = "x"};
  oconfig_item_t removed = string_option("Instance", &value);
  oconfig_item_t dir = string_option("Directory", &path);
  dir.children = &removed;
  dir.children_num = 1;

  // once inside a <Directory> block, once directly inside <Plugin>
  oconfig_item_t *children[] = {&dir, &removed};
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(children); i++) {
    oconfig_item_t ci = {.children = children[i], .children_num = 1};
    EXPECT_EQ_INT(-1, fc_config(&ci));
  }

  return 0;
}

static int write_file(char const *dir, char const *name) {
  char path[PATH_MAX];
  ssnprintf(path, sizeof(path), "%s/%s", dir, name);

  FILE *fh = fopen(path, "w");
  if (fh == NULL)
    return -1;
  fputs("1234", fh);
  return fclose(fh);
}

DEF_TEST(read_dir_recursive) {
  char root[] = "/tmp/collectd_filecount.XXXXXX";
  CHECK_NOT_NULL(mkdtemp(root));
  char sub[PATH_MAX];
  ssnprintf(sub, sizeof(sub), "%s/sub", root);
  CHECK_ZERO(mkdir(sub, 0700));
  CHECK_ZERO(write_file(root, "one"));
  CHECK_ZERO(write_file(sub, "two"));

  struct {
    int options;
    int want_num;
    int want_size;
  } cases[] = {
      {.options = FC_RECURSIVE | FC_REGULAR, .want_num = 2, .want_size = 8},
      {.options = FC_REGULAR, .want_num = 1, .want_size = 4},
      // without recursion, "sub" itself is counted
      {.options = 0, .want_num = 2, .want_size = 4},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    fc_directory_conf_t dir = {.path = root, .options = cases[i].options};
    metric_family_t fams[FAM_MAX];
    memcpy(fams, fams_template, sizeof(fams));

    CHECK_ZERO(fc_read_dir(&dir, fams));
    EXPECT_EQ_INT(cases[i].want_num, (int)dir.files_num);
    EXPECT_EQ_INT(cases[i].want_size, (int)dir.files_size);

    for (size_t j = 0; j < FAM_MAX; j++)
      metric_family_metric_reset(&fams[j]);
  }

  char path[PATH_MAX];
  ssnprintf(path, sizeof(path), "%s/two", sub);
  CHECK_ZERO(unlink(path));
  ssnprintf(path, sizeof(path), "%s/one", root);
  CHECK_ZERO(unlink(path));
  CHECK_ZERO(rmdir(sub));
  CHECK_ZERO(rmdir(root));

  return 0;
}

DEF_TEST(read_dir_depth_limit) {
  char root[] = "/tmp/collectd_filecount.XXXXXX";
  CHECK_NOT_NULL(mkdtemp(root));

  // one file in the deepest directory which is read and one below it
  char path[PATH_MAX];
  sstrncpy(path, root, sizeof(path));
  size_t len = strlen(path);
  for (int i = 1; i <= FC_MAX_DEPTH + 1; i++) {
    ssnprintf(path + len, sizeof(path) - len, "/d");
    len += strlen("/d");
    CHECK_ZERO(mkdir(path, 0700));
    if (i >= FC_MAX_DEPTH)
      CHECK_ZERO(write_file(path, "f"));
  }

  fc_directory_conf_t dir = {.path = root, .options = FC_RECURSIVE};
  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  CHECK_ZERO(fc_read_dir(&dir, fams));
  EXPECT_EQ_INT(1, (int)dir.files_num);
  OK(dir.depth_exceeded);

  for (size_t j = 0; j < FAM_MAX; j++)
    metric_family_metric_reset(&fams[j]);

  for (int i = FC_MAX_DEPTH + 1; i >= 1; i--) {
    if (i >= FC_MAX_DEPTH) {
      char file[PATH_MAX];
      ssnprintf(file, sizeof(file), "%s/f", path);
      CHECK_ZERO(unlink(file));
    }
    CHECK_ZERO(rmdir(path));
    len -= strlen("/d");
    path[len] = '\0';
  }
  CHECK_ZERO(rmdir(root));

  return 0;
}

int main(void) {
  RUN_TEST(append_dir_default);
  RUN_TEST(append_dir_labels);
  RUN_TEST(config_dir_rejects_duplicate_label);
  RUN_TEST(config_fails_on_invalid_option);
  RUN_TEST(read_dir_recursive);
  RUN_TEST(read_dir_depth_limit);

  END_TEST;
}
