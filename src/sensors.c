/**
 * collectd - src/sensors.c
 * Copyright (C) 2005-2008  Florian octo Forster
 * Copyright (C) 2006       Luboš Staněk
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
 *   Florian octo Forster <octo at collectd.org>
 *
 *   Lubos Stanek <lubek at users.sourceforge.net> Wed Oct 27, 2006
 *   - config ExtendedSensorNaming option
 *   - precise sensor feature selection (chip-bus-address/type-feature)
 *     with ExtendedSensorNaming
 *   - more sensor features (finite list)
 *   - honor sensors.conf's ignored
 *   - config Sensor option
 *   - config IgnoreSelected option
 *
 *   Henrique de Moraes Holschuh <hmh at debian.org>
 *   - use default libsensors config file on API 0x400
 *   - config SensorConfigFile option
 **/

#include "collectd.h"

#include "plugin.h"
#include "utils/common/common.h"
#include "utils/ignorelist/ignorelist.h"
#include "utils/strbuf/strbuf.h"

#if defined(HAVE_SENSORS_SENSORS_H)
#include <sensors/sensors.h>
#endif

static const char *config_keys[] = {"Sensor", "IgnoreSelected",
                                    "SensorConfigFile", "UseLabels"};
static int config_keys_num = STATIC_ARRAY_SIZE(config_keys);

typedef struct featurelist {
  const sensors_chip_name *chip;
  const sensors_feature *feature;
  const sensors_subfeature *subfeature;
  struct featurelist *next;
} featurelist_t;

static char *conffile;
static bool use_labels;

enum {
  FAM_VOLTAGE,
  FAM_CURRENT,
  FAM_FAN_SPEED,
  FAM_TEMPERATURE,
  FAM_POWER,
  FAM_HUMIDITY,
  FAM_MAX,
};

static metric_family_t const fams_template[FAM_MAX] = {
    [FAM_VOLTAGE] =
        {
            .name = "hw.voltage",
            .help = "Voltage measured by the sensor.",
            .unit = "V",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_CURRENT] =
        {
            .name = "hw.current",
            .help = "Electric current measured by the sensor.",
            .unit = "A",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_FAN_SPEED] =
        {
            .name = "hw.fan.speed",
            .help = "Fan speed in revolutions per minute.",
            .unit = "rpm",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_TEMPERATURE] =
        {
            .name = "hw.temperature",
            .help = "Temperature in degrees Celsius.",
            .unit = "Cel",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_POWER] =
        {
            .name = "hw.power",
            .help = "Instantaneous power consumed by the component.",
            .unit = "W",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_HUMIDITY] =
        {
            .name = "hw.humidity",
            .help = "Relative humidity measured by the sensor.",
            .unit = "1",
            .type = METRIC_TYPE_GAUGE,
        },
};

/* Value of the "hw.type" label of each family. */
static char const *const hw_types[FAM_MAX] = {
    [FAM_VOLTAGE] = "voltage", [FAM_CURRENT] = "current",
    [FAM_FAN_SPEED] = "fan",   [FAM_TEMPERATURE] = "temperature",
    [FAM_POWER] = "power",     [FAM_HUMIDITY] = "humidity",
};

/* Type names used to match the "Sensor" option. */
static char const *const match_types[FAM_MAX] = {
    [FAM_VOLTAGE] = "voltage",    [FAM_CURRENT] = "current",
    [FAM_FAN_SPEED] = "fanspeed", [FAM_TEMPERATURE] = "temperature",
    [FAM_POWER] = "power",        [FAM_HUMIDITY] = "humidity",
};

static featurelist_t *first_feature;
static ignorelist_t *sensor_list;

static int sensors_config(const char *key, const char *value) {
  if (sensor_list == NULL)
    sensor_list = ignorelist_create(1);

  if (strcasecmp(key, "SensorConfigFile") == 0) {
    char *tmp = strdup(value);
    if (tmp != NULL) {
      sfree(conffile);
      conffile = tmp;
    }
  } else if (strcasecmp(key, "Sensor") == 0) {
    if (ignorelist_add(sensor_list, value)) {
      ERROR("sensors plugin: "
            "Cannot add value to ignorelist.");
      return 1;
    }
  } else if (strcasecmp(key, "IgnoreSelected") == 0) {
    ignorelist_set_invert(sensor_list, 1);
    if (IS_TRUE(value))
      ignorelist_set_invert(sensor_list, 0);
  } else if (strcasecmp(key, "UseLabels") == 0) {
    use_labels = IS_TRUE(value);
  } else {
    return -1;
  }

  return 0;
}

static void sensors_free_features(void) {
  featurelist_t *nextft;

  if (first_feature == NULL)
    return;

  sensors_cleanup();

  for (featurelist_t *thisft = first_feature; thisft != NULL; thisft = nextft) {
    nextft = thisft->next;
    sfree(thisft);
  }
  first_feature = NULL;
}

static int sensors_load_conf(void) {
  static int call_once;

  FILE *fh = NULL;
  featurelist_t *last_feature = NULL;

  const sensors_chip_name *chip;
  int chip_num;

  int status;

  if (call_once)
    return 0;

  call_once = 1;

  if (conffile != NULL) {
    fh = fopen(conffile, "r");
    if (fh == NULL) {
      ERROR("sensors plugin: fopen(%s) failed: %s", conffile, STRERRNO);
      return -1;
    }
  }

  status = sensors_init(fh);
  if (fh)
    fclose(fh);

  if (status != 0) {
    ERROR("sensors plugin: Cannot initialize sensors. "
          "Data will not be collected.");
    return -1;
  }

  chip_num = 0;
  while ((chip = sensors_get_detected_chips(NULL, &chip_num)) != NULL) {
    const sensors_feature *feature;
    int feature_num = 0;

    while ((feature = sensors_get_features(chip, &feature_num)) != NULL) {
      const sensors_subfeature *subfeature;
      int subfeature_num = 0;

      /* Only handle voltage, fanspeeds and temperatures */
      if ((feature->type != SENSORS_FEATURE_IN) &&
          (feature->type != SENSORS_FEATURE_FAN) &&
          (feature->type != SENSORS_FEATURE_TEMP) &&
#if SENSORS_API_VERSION >= 0x402
          (feature->type != SENSORS_FEATURE_CURR) &&
#endif
#if SENSORS_API_VERSION >= 0x431
          (feature->type != SENSORS_FEATURE_HUMIDITY) &&
#endif
          (feature->type != SENSORS_FEATURE_POWER)) {
        DEBUG("sensors plugin: sensors_load_conf: "
              "Ignoring feature `%s', "
              "because its type is not "
              "supported.",
              feature->name);
        continue;
      }

      while ((subfeature = sensors_get_all_subfeatures(
                  chip, feature, &subfeature_num)) != NULL) {
        featurelist_t *fl;

        if ((subfeature->type != SENSORS_SUBFEATURE_IN_INPUT) &&
            (subfeature->type != SENSORS_SUBFEATURE_FAN_INPUT) &&
            (subfeature->type != SENSORS_SUBFEATURE_TEMP_INPUT) &&
#if SENSORS_API_VERSION >= 0x402
            (subfeature->type != SENSORS_SUBFEATURE_CURR_INPUT) &&
#endif
#if SENSORS_API_VERSION >= 0x431
            (subfeature->type != SENSORS_SUBFEATURE_HUMIDITY_INPUT) &&
#endif
            (subfeature->type != SENSORS_SUBFEATURE_POWER_INPUT))
          continue;

        fl = calloc(1, sizeof(*fl));
        if (fl == NULL) {
          ERROR("sensors plugin: calloc failed.");
          continue;
        }

        fl->chip = chip;
        fl->feature = feature;
        fl->subfeature = subfeature;

        if (first_feature == NULL)
          first_feature = fl;
        else
          last_feature->next = fl;
        last_feature = fl;
      } /* while (subfeature) */
    }   /* while (feature) */
  }     /* while (chip) */

  if (first_feature == NULL) {
    sensors_cleanup();
    INFO("sensors plugin: lm_sensors reports no "
         "features. Data will not be collected.");
    return -1;
  }

  return 0;
} /* int sensors_load_conf */

static int sensors_shutdown(void) {
  sensors_free_features();
  ignorelist_free(sensor_list);

  return 0;
} /* int sensors_shutdown */

/* sensors_family returns the index of the family reporting features of the
 * given type, or -1 if the type is not supported. */
static int sensors_family(int feature_type) {
  switch (feature_type) {
  case SENSORS_FEATURE_IN:
    return FAM_VOLTAGE;
  case SENSORS_FEATURE_FAN:
    return FAM_FAN_SPEED;
  case SENSORS_FEATURE_TEMP:
    return FAM_TEMPERATURE;
  case SENSORS_FEATURE_POWER:
    return FAM_POWER;
#if SENSORS_API_VERSION >= 0x402
  case SENSORS_FEATURE_CURR:
    return FAM_CURRENT;
#endif
#if SENSORS_API_VERSION >= 0x431
  case SENSORS_FEATURE_HUMIDITY:
    return FAM_HUMIDITY;
#endif
  default:
    return -1;
  }
} /* int sensors_family */

/* sensors_append appends one reading to the matching family in fams, unless
 * the sensor is ignored by il. label is the sensor's descriptive label if
 * "UseLabels" is enabled and NULL otherwise. */
static void sensors_append(metric_family_t *fams, int feature_type,
                           char const *chip, char const *feature,
                           char const *label, double value, ignorelist_t *il) {
  int fam = sensors_family(feature_type);
  if (fam < 0)
    return;

  strbuf_t match_key = STRBUF_CREATE;
  strbuf_printf(&match_key, "%s/%s-%s", chip, match_types[fam],
                (label != NULL) ? label : feature);
  if (il != NULL && ignorelist_match(il, match_key.ptr)) {
    STRBUF_DESTROY(match_key);
    return;
  }
  STRBUF_DESTROY(match_key);

  /* libsensors reports relative humidity in percent. */
  if (fam == FAM_HUMIDITY)
    value /= 100.0;

  strbuf_t id = STRBUF_CREATE;
  strbuf_printf(&id, "%s/%s", chip, feature);

  metric_t m = {.value.gauge = value};
  metric_label_set(&m, "hw.id", id.ptr);
  metric_label_set(&m, "hw.name", feature);
  metric_label_set(&m, "hw.parent", chip);
  metric_label_set(&m, "hw.sensor_location", label);
  metric_label_set(&m, "hw.type", hw_types[fam]);

  metric_family_metric_append(&fams[fam], m);
  metric_reset(&m);
  STRBUF_DESTROY(id);
} /* void sensors_append */

static int sensors_read(void) {
  if (sensors_load_conf() != 0)
    return -1;

  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  for (featurelist_t *fl = first_feature; fl != NULL; fl = fl->next) {
    double value = NAN;
    if (sensors_get_value(fl->chip, fl->subfeature->number, &value) < 0)
      continue;

    char chip[DATA_MAX_NAME_LEN] = {0};
    if (sensors_snprintf_chip_name(chip, sizeof(chip), fl->chip) < 0)
      continue;

    char *label = use_labels ? sensors_get_label(fl->chip, fl->feature) : NULL;

    sensors_append(fams, fl->feature->type, chip, fl->feature->name, label,
                   value, sensor_list);

    sfree(label);
  } /* for fl = first_feature .. NULL */

  int ret = 0;
  for (size_t i = 0; i < FAM_MAX; i++) {
    int status = plugin_dispatch_metric_family(&fams[i]);
    if (status != 0) {
      ERROR("sensors plugin: plugin_dispatch_metric_family failed: %s",
            STRERROR(status));
      ret = status;
    }

    metric_family_metric_reset(&fams[i]);
  }

  return ret;
} /* int sensors_read */

void module_register(void) {
  plugin_register_config("sensors", sensors_config, config_keys,
                         config_keys_num);
  plugin_register_read("sensors", sensors_read);
  plugin_register_shutdown("sensors", sensors_shutdown);
} /* void module_register */
