/**
 * collectd - src/filecount.c
 * Copyright (C) 2008  Alessandro Iurlano
 * Copyright (C) 2008  Florian octo Forster
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; only version 2 of the License is applicable.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin St, Fifth Floor, Boston, MA  02110-1301 USA
 *
 * Authors:
 *   Alessandro Iurlano <alessandro.iurlano at gmail.com>
 *   Florian octo Forster <octo at collectd.org>
 **/

#include "collectd.h"

#include "plugin.h"
#include "utils/common/common.h"

#include <dirent.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <sys/stat.h>
#include <sys/types.h>

#define FC_RECURSIVE 1
#define FC_HIDDEN 2
#define FC_REGULAR 4

/* How many levels below the configured directory are read. Limits the stack
 * used by the recursion. */
#define FC_MAX_DEPTH 256

enum {
  FAM_COUNT,
  FAM_SIZE,
  FAM_MAX,
};

static metric_family_t const fams_template[FAM_MAX] = {
    [FAM_COUNT] =
        {
            .name = "file.count",
            .help = "Number of files matched in the directory.",
            .unit = "{file}",
            .type = METRIC_TYPE_UP_DOWN,
        },
    [FAM_SIZE] =
        {
            .name = "file.size",
            .help = "Combined size of the files matched in the directory.",
            .unit = "By",
            .type = METRIC_TYPE_UP_DOWN,
        },
};

static char const *const directory_label = "file.directory";

struct fc_directory_conf_s {
  char *path;
  // labels of the metrics, including "file.directory"
  label_set_t labels;

  int options;

  /* Data counters */
  uint64_t files_num;
  uint64_t files_size;

  /* Selectors */
  char *name;
  int64_t mtime;
  int64_t size;

  /* Helper for the recursive functions */
  time_t now;
  int depth;
  bool depth_exceeded;
};
typedef struct fc_directory_conf_s fc_directory_conf_t;

static fc_directory_conf_t **directories;
static size_t directories_num;

static void fc_free_dir(fc_directory_conf_t *dir) {
  sfree(dir->path);
  label_set_reset(&dir->labels);
  sfree(dir->name);

  sfree(dir);
} /* void fc_free_dir */

static void fc_append_dir(fc_directory_conf_t const *dir,
                          metric_family_t *fams) {
  // metric_family_metric_append() copies the labels.
  metric_t m = {.label = dir->labels};

  m.value.up_down = (int64_t)dir->files_num;
  metric_family_metric_append(&fams[FAM_COUNT], m);

  m.value.up_down = (int64_t)dir->files_size;
  metric_family_metric_append(&fams[FAM_SIZE], m);
} /* void fc_append_dir */

/*
 * Config:
 * <Plugin filecount>
 *   <Directory /path/to/dir>
 *     Label "example.name" "foobar"
 *     Name "*.conf"
 *     MTime -3600
 *     Size "+10M"
 *     Recursive true
 *     IncludeHidden false
 *   </Directory>
 * </Plugin>
 *
 * Collect:
 * - Number of files
 * - Total size
 */

static int fc_config_add_dir_label(fc_directory_conf_t *dir,
                                   oconfig_item_t *ci) {
  if ((ci->values_num != 2) || (ci->values[0].type != OCONFIG_TYPE_STRING) ||
      (ci->values[1].type != OCONFIG_TYPE_STRING)) {
    ERROR("filecount plugin: The `Label' config option needs exactly two "
          "string arguments.");
    return -1;
  }

  char const *name = ci->values[0].value.string;
  int status = label_set_add(&dir->labels, name, ci->values[1].value.string);
  if (status != 0) {
    ERROR("filecount plugin: Adding the label `%s' failed: %s", name,
          STRERROR(status));
    return -1;
  }

  return 0;
} /* int fc_config_add_dir_label */

static int fc_config_add_dir_mtime(fc_directory_conf_t *dir,
                                   oconfig_item_t *ci) {
  if ((ci->values_num != 1) || ((ci->values[0].type != OCONFIG_TYPE_STRING) &&
                                (ci->values[0].type != OCONFIG_TYPE_NUMBER))) {
    ERROR("filecount plugin: The `MTime' config option needs exactly one "
          "string or numeric argument.");
    return -1;
  }

  if (ci->values[0].type == OCONFIG_TYPE_NUMBER) {
    dir->mtime = (int64_t)ci->values[0].value.number;
    return 0;
  }

  errno = 0;
  char *endptr = NULL;
  double temp = strtod(ci->values[0].value.string, &endptr);
  if ((errno != 0) || (endptr == NULL) ||
      (endptr == ci->values[0].value.string)) {
    ERROR("filecount plugin: Converting `%s' to a number failed.",
          ci->values[0].value.string);
    return -1;
  }

  switch (*endptr) {
  case 0:
  case 's':
  case 'S':
    break;

  case 'm':
  case 'M':
    temp *= 60;
    break;

  case 'h':
  case 'H':
    temp *= 3600;
    break;

  case 'd':
  case 'D':
    temp *= 86400;
    break;

  case 'w':
  case 'W':
    temp *= 7 * 86400;
    break;

  case 'y':
  case 'Y':
    temp *= 31557600; /* == 365.25 * 86400 */
    break;

  default:
    ERROR("filecount plugin: Invalid suffix for `MTime': `%c'", *endptr);
    return -1;
  } /* switch (*endptr) */

  dir->mtime = (int64_t)temp;

  return 0;
} /* int fc_config_add_dir_mtime */

static int fc_config_add_dir_size(fc_directory_conf_t *dir,
                                  oconfig_item_t *ci) {
  if ((ci->values_num != 1) || ((ci->values[0].type != OCONFIG_TYPE_STRING) &&
                                (ci->values[0].type != OCONFIG_TYPE_NUMBER))) {
    ERROR("filecount plugin: The `Size' config option needs exactly one "
          "string or numeric argument.");
    return -1;
  }

  if (ci->values[0].type == OCONFIG_TYPE_NUMBER) {
    dir->size = (int64_t)ci->values[0].value.number;
    return 0;
  }

  errno = 0;
  char *endptr = NULL;
  double temp = strtod(ci->values[0].value.string, &endptr);
  if ((errno != 0) || (endptr == NULL) ||
      (endptr == ci->values[0].value.string)) {
    ERROR("filecount plugin: Converting `%s' to a number failed.",
          ci->values[0].value.string);
    return -1;
  }

  switch (*endptr) {
  case 0:
  case 'b':
  case 'B':
    break;

  case 'k':
  case 'K':
    temp *= 1000.0;
    break;

  case 'm':
  case 'M':
    temp *= 1000.0 * 1000.0;
    break;

  case 'g':
  case 'G':
    temp *= 1000.0 * 1000.0 * 1000.0;
    break;

  case 't':
  case 'T':
    temp *= 1000.0 * 1000.0 * 1000.0 * 1000.0;
    break;

  case 'p':
  case 'P':
    temp *= 1000.0 * 1000.0 * 1000.0 * 1000.0 * 1000.0;
    break;

  default:
    ERROR("filecount plugin: Invalid suffix for `Size': `%c'", *endptr);
    return -1;
  } /* switch (*endptr) */

  dir->size = (int64_t)temp;

  return 0;
} /* int fc_config_add_dir_size */

static int fc_config_add_dir_option(fc_directory_conf_t *dir,
                                    oconfig_item_t *ci, int bit) {
  if ((ci->values_num != 1) || (ci->values[0].type != OCONFIG_TYPE_BOOLEAN)) {
    ERROR("filecount plugin: The `Recursive' config options needs exactly "
          "one boolean argument.");
    return -1;
  }

  if (ci->values[0].value.boolean)
    dir->options |= bit;
  else
    dir->options &= ~bit;

  return 0;
} /* int fc_config_add_dir_option */

static int fc_config_add_dir(oconfig_item_t *ci) {
  if ((ci->values_num != 1) || (ci->values[0].type != OCONFIG_TYPE_STRING)) {
    ERROR("filecount plugin: `Directory' needs exactly one string "
          "argument.");
    return -1;
  }

  /* Initialize `dir' */
  fc_directory_conf_t *dir = calloc(1, sizeof(*dir));
  if (dir == NULL) {
    ERROR("filecount plugin: calloc failed.");
    return -1;
  }

  dir->path = strdup(ci->values[0].value.string);
  if (dir->path == NULL) {
    ERROR("filecount plugin: strdup failed.");
    fc_free_dir(dir);
    return -1;
  }

  dir->options = FC_RECURSIVE | FC_REGULAR;

  int status = label_set_add(&dir->labels, directory_label, dir->path);
  if (status != 0) {
    ERROR("filecount plugin: Adding the label `%s' failed: %s", directory_label,
          STRERROR(status));
    fc_free_dir(dir);
    return -1;
  }

  for (int i = 0; i < ci->children_num; i++) {
    oconfig_item_t *option = ci->children + i;

    if (strcasecmp("Label", option->key) == 0)
      status = fc_config_add_dir_label(dir, option);
    else if (strcasecmp("Name", option->key) == 0)
      status = cf_util_get_string(option, &dir->name);
    else if (strcasecmp("MTime", option->key) == 0)
      status = fc_config_add_dir_mtime(dir, option);
    else if (strcasecmp("Size", option->key) == 0)
      status = fc_config_add_dir_size(dir, option);
    else if (strcasecmp("Recursive", option->key) == 0)
      status = fc_config_add_dir_option(dir, option, FC_RECURSIVE);
    else if (strcasecmp("IncludeHidden", option->key) == 0)
      status = fc_config_add_dir_option(dir, option, FC_HIDDEN);
    else if (strcasecmp("RegularOnly", option->key) == 0)
      status = fc_config_add_dir_option(dir, option, FC_REGULAR);
    else {
      ERROR("filecount plugin: fc_config_add_dir: "
            "Option `%s' not allowed here.",
            option->key);
      status = -1;
    }

    if (status != 0)
      break;
  } /* for (ci->children) */

  if (status != 0) {
    fc_free_dir(dir);
    return -1;
  }

  /* Ready to add it to list */
  fc_directory_conf_t **temp =
      realloc(directories, sizeof(*directories) * (directories_num + 1));
  if (temp == NULL) {
    ERROR("filecount plugin: realloc failed.");
    fc_free_dir(dir);
    return -1;
  }

  directories = temp;
  directories[directories_num] = dir;
  directories_num++;

  return 0;
} /* int fc_config_add_dir */

static int fc_config(oconfig_item_t *ci) {
  for (int i = 0; i < ci->children_num; i++) {
    oconfig_item_t *child = ci->children + i;
    if (strcasecmp("Directory", child->key) != 0) {
      ERROR("filecount plugin: Unknown config option `%s'.", child->key);
      return -1;
    }

    int status = fc_config_add_dir(child);
    if (status != 0)
      return status;
  } /* for (ci->children) */

  return 0;
} /* int fc_config */

static int fc_init(void) {
  if (directories_num < 1) {
    WARNING("filecount plugin: No directories have been configured.");
    return -1;
  }

  return 0;
} /* int fc_init */

static unsigned int fc_walk_opts(fc_directory_conf_t const *dir) {
  unsigned int opts = 0;

  if (dir->options & FC_HIDDEN) {
    opts |= WALK_DIR_INCLUDE_HIDDEN;
  }

  return opts;
}

static int fc_read_dir_callback(const char *dirname, const char *filename,
                                void *user_data) {
  fc_directory_conf_t *dir = user_data;
  char abs_path[PATH_MAX];
  struct stat statbuf;

  if (dir == NULL)
    return -1;

  int status = snprintf(abs_path, sizeof(abs_path), "%s/%s", dirname, filename);
  if ((status < 0) || ((size_t)status >= sizeof(abs_path))) {
    /* Walking a truncated path could visit a parent directory again. */
    ERROR("filecount plugin: Path of \"%s\" in \"%s\" is too long.", filename,
          dirname);
    return -1;
  }

  status = lstat(abs_path, &statbuf);
  if (status != 0) {
    ERROR("filecount plugin: stat (%s) failed.", abs_path);
    return -1;
  }

  /* The recursion is done here rather than with WALK_DIR_RECURSIVELY, so that
   * its depth can be limited. */
  if (S_ISDIR(statbuf.st_mode) && (dir->options & FC_RECURSIVE)) {
    if (dir->depth >= FC_MAX_DEPTH) {
      if (!dir->depth_exceeded)
        WARNING("filecount plugin: \"%s\" has directories more than %d levels "
                "deep. These are ignored.",
                dir->path, FC_MAX_DEPTH);
      dir->depth_exceeded = true;
      return 0;
    }

    dir->depth++;
    status =
        walk_directory(abs_path, fc_read_dir_callback, dir, fc_walk_opts(dir));
    dir->depth--;
    /* The directory vanished. */
    return (status == ENOENT) ? 0 : status;
  }

  if ((dir->options & FC_REGULAR) && !S_ISREG(statbuf.st_mode)) {
    return 0;
  }

  if (dir->name != NULL) {
    status = fnmatch(dir->name, filename, /* flags = */ 0);
    if (status != 0)
      return 0;
  }

  if (!S_ISREG(statbuf.st_mode)) {
    dir->files_num++;
    return 0;
  }

  if (dir->mtime != 0) {
    time_t mtime = dir->now;

    if (dir->mtime < 0)
      mtime += dir->mtime;
    else
      mtime -= dir->mtime;

    DEBUG("filecount plugin: Only collecting files that were touched %s %u.",
          (dir->mtime < 0) ? "after" : "before", (unsigned int)mtime);

    if (((dir->mtime < 0) && (statbuf.st_mtime < mtime)) ||
        ((dir->mtime > 0) && (statbuf.st_mtime > mtime)))
      return 0;
  }

  if (dir->size != 0) {
    off_t size;

    if (dir->size < 0)
      size = (off_t)((-1) * dir->size);
    else
      size = (off_t)dir->size;

    if (((dir->size < 0) && (statbuf.st_size > size)) ||
        ((dir->size > 0) && (statbuf.st_size < size)))
      return 0;
  }

  dir->files_num++;
  dir->files_size += (uint64_t)statbuf.st_size;

  return 0;
} /* int fc_read_dir_callback */

static int fc_read_dir(fc_directory_conf_t *dir, metric_family_t *fams) {
  dir->files_num = 0;
  dir->files_size = 0;
  dir->depth = 0;
  dir->depth_exceeded = false;

  if (dir->mtime != 0)
    dir->now = time(NULL);

  int status =
      walk_directory(dir->path, fc_read_dir_callback, dir, fc_walk_opts(dir));
  if (status != 0) {
    WARNING("filecount plugin: walk_directory (%s) failed.", dir->path);
    return -1;
  }

  fc_append_dir(dir, fams);

  return 0;
} /* int fc_read_dir */

static int fc_read(void) {
  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  for (size_t i = 0; i < directories_num; i++)
    fc_read_dir(directories[i], fams);

  int ret = 0;
  for (size_t i = 0; i < FAM_MAX; i++) {
    int status = plugin_dispatch_metric_family(&fams[i]);
    if (status != 0) {
      ERROR("filecount plugin: plugin_dispatch_metric_family failed: %s",
            STRERROR(status));
      ret = status;
    }
    metric_family_metric_reset(&fams[i]);
  }

  return ret;
} /* int fc_read */

void module_register(void) {
  plugin_register_complex_config("filecount", fc_config);
  plugin_register_init("filecount", fc_init);
  plugin_register_read("filecount", fc_read);
} /* void module_register */
