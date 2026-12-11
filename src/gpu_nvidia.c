/*
Copyright 2018 Evgeny Naumov

Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/

#include "daemon/collectd.h"
#include "daemon/plugin.h"
#include "utils/common/common.h"

#include <nvml.h>
#include <stdint.h>
#include <stdio.h>

#define PLUGIN_NAME "gpu_nvidia"

static nvmlReturn_t nv_status = NVML_SUCCESS;
static char *nv_errline = "";

#define TRY_CATCH(f, label)                                                    \
  if ((nv_status = f) != NVML_SUCCESS) {                                       \
    nv_errline = #f;                                                           \
    goto label;                                                                \
  }

#define TRY_CATCH_OPTIONAL(f, label)                                           \
  if ((nv_status = f) != NVML_SUCCESS &&                                       \
      nv_status != NVML_ERROR_NOT_SUPPORTED) {                                 \
    nv_errline = #f;                                                           \
    goto label;                                                                \
  }

#define TRY(f) TRY_CATCH(f, CATCH)
#define TRYOPT(f) TRY_CATCH_OPTIONAL(f, CATCH)

#define KEY_GPUINDEX "GPUIndex"
#define KEY_IGNORESELECTED "IgnoreSelected"
#define KEY_INSTANCE_BY_GPUINDEX "InstanceByGPUIndex"
#define KEY_INSTANCE_BY_GPUNAME "InstanceByGPUName"

static const char *config_keys[] = {KEY_GPUINDEX, KEY_IGNORESELECTED,
                                    KEY_INSTANCE_BY_GPUINDEX,
                                    KEY_INSTANCE_BY_GPUNAME};
static const unsigned int n_config_keys = STATIC_ARRAY_SIZE(config_keys);

// This is a bitflag, necessitating the (extremely conservative) assumption
// that there are no more than 64 GPUs on this system.
static uint64_t conf_match_mask = 0;
static bool conf_mask_is_exclude = 0;

#ifdef NVML_DEVICE_UUID_V2_BUFFER_SIZE
#define GPU_UUID_BUFFER_SIZE NVML_DEVICE_UUID_V2_BUFFER_SIZE
#else
#define GPU_UUID_BUFFER_SIZE NVML_DEVICE_UUID_BUFFER_SIZE
#endif

static char const *const label_id = "hw.id";
static char const *const label_name = "hw.name";
static char const *const label_model = "hw.model";
static char const *const label_vendor = "hw.vendor";
static char const *const label_type = "hw.type";
static char const *const label_task = "hw.gpu.task";
static char const *const label_frequency_domain = "hw.frequency.domain";
static char const *const label_sensor_location = "hw.sensor_location";

enum {
  FAM_GPU_MEMORY_USAGE = 0,
  FAM_GPU_MEMORY_LIMIT,
  FAM_GPU_MEMORY_UTILIZATION,
  FAM_GPU_UTILIZATION,
  FAM_FREQUENCY,
  FAM_FAN_SPEED_RATIO,
  FAM_TEMPERATURE,
  FAM_POWER,
  FAM_ENERGY,
  FAM_MAX,
};

static int nvml_config(const char *key, const char *value) {
  if (strcasecmp(key, KEY_GPUINDEX) == 0) {
    char *eptr;
    unsigned long device_ix = strtoul(value, &eptr, 10);
    if (eptr == value) {
      ERROR(PLUGIN_NAME ": Failed to parse GPUIndex value \"%s\"", value);
      return -1;
    }
    if (device_ix >= 64) {
      ERROR(PLUGIN_NAME
            ": At most 64 GPUs (0 <= GPUIndex < 64) are supported!");
      return -2;
    }
    conf_match_mask |= UINT64_C(1) << device_ix;
  } else if (strcasecmp(key, KEY_IGNORESELECTED) == 0) {
    conf_mask_is_exclude = IS_TRUE(value);
  } else if ((strcasecmp(key, KEY_INSTANCE_BY_GPUINDEX) == 0) ||
             (strcasecmp(key, KEY_INSTANCE_BY_GPUNAME) == 0)) {
    // The GPU index and name are always reported as the "hw.name" and
    // "hw.model" labels. The options are accepted for compatibility with v5.
    NOTICE(PLUGIN_NAME ": The \"%s\" option has no effect and will be "
                       "removed in a future version.",
           key);
  } else {
    ERROR(PLUGIN_NAME ": Unrecognized config option %s", key);
    return -10;
  }

  return 0;
}

static int nvml_init(void) {
  TRY(nvmlInit());
  return 0;

CATCH:
  ERROR(PLUGIN_NAME ": NVML init failed with %d", nv_status);
  return -1;
}

static int nvml_shutdown(void) {
  TRY(nvmlShutdown());
  return 0;

CATCH:
  ERROR(PLUGIN_NAME ": NVML shutdown failed with %d", nv_status);
  return -1;
}

/* gpu_labels sets the labels that identify a GPU on the template metric "m".
 * The generic "hw.*" metrics additionally require the "hw.type" label, which
 * is set when "with_type" is true. */
static int gpu_labels(metric_t *m, char const *uuid, char const *index,
                      char const *model, bool with_type) {
  int status = metric_label_set(m, label_id, uuid);
  status = status || metric_label_set(m, label_name, index);
  status = status || metric_label_set(m, label_model, model);
  status = status || metric_label_set(m, label_vendor, "NVIDIA");
  if (with_type) {
    status = status || metric_label_set(m, label_type, "gpu");
  }
  return status;
}

static int nvml_read(void) {
  metric_family_t fams[FAM_MAX] = {
      [FAM_GPU_MEMORY_USAGE] =
          {
              .name = "hw.gpu.memory.usage",
              .help = "GPU memory used.",
              .unit = "By",
              .type = METRIC_TYPE_UP_DOWN,
          },
      [FAM_GPU_MEMORY_LIMIT] =
          {
              .name = "hw.gpu.memory.limit",
              .help = "Size of the GPU memory.",
              .unit = "By",
              .type = METRIC_TYPE_UP_DOWN,
          },
      [FAM_GPU_MEMORY_UTILIZATION] =
          {
              .name = "hw.gpu.memory.utilization",
              .help = "Fraction of GPU memory used.",
              .unit = "1",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_GPU_UTILIZATION] =
          {
              .name = "hw.gpu.utilization",
              .help = "Fraction of time spent in a specific task.",
              .unit = "1",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_FREQUENCY] =
          {
              .name = "hw.frequency",
              .help = "Current frequency of the GPU clock domain.",
              .unit = "Hz",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_FAN_SPEED_RATIO] =
          {
              .name = "hw.fan.speed_ratio",
              .help = "Fan speed expressed as a fraction of its maximum speed.",
              .unit = "1",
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
      [FAM_ENERGY] =
          {
              .name = "hw.energy",
              .help = "Energy consumed by the component.",
              .unit = "J",
              .type = METRIC_TYPE_COUNTER_FP,
          },
  };

  unsigned int device_count;
  TRY_CATCH(nvmlDeviceGetCount(&device_count), CATCH_NOCOUNT);

  if (device_count > 64) {
    device_count = 64;
  }

  for (unsigned int ix = 0; ix < device_count; ix++) {
    bool is_match =
        ((UINT64_C(1) << ix) & conf_match_mask) || (conf_match_mask == 0);
    if (conf_mask_is_exclude == is_match) {
      continue;
    }

    // Template metrics, freed at the end of the loop body and in "CATCH".
    metric_t m = {0};
    metric_t m_hw = {0};

    nvmlDevice_t dev;
    TRY(nvmlDeviceGetHandleByIndex(ix, &dev));

    char uuid[GPU_UUID_BUFFER_SIZE] = {0};
    TRY(nvmlDeviceGetUUID(dev, uuid, sizeof(uuid)));

    char dev_name[NVML_DEVICE_NAME_BUFFER_SIZE] = {0};
    TRY(nvmlDeviceGetName(dev, dev_name, sizeof(dev_name)));

    char index[16];
    ssnprintf(index, sizeof(index), "%u", ix);

    if ((gpu_labels(&m, uuid, index, dev_name, false) != 0) ||
        (gpu_labels(&m_hw, uuid, index, dev_name, true) != 0)) {
      ERROR(PLUGIN_NAME ": Setting labels for GPU %u failed.", ix);
      metric_reset(&m);
      metric_reset(&m_hw);
      continue;
    }

    // Try to be as lenient as possible with the variety of devices that are
    // out there, ignoring any NOT_SUPPORTED errors gently.
    nvmlMemory_t meminfo;
    TRYOPT(nvmlDeviceGetMemoryInfo(dev, &meminfo))
    if (nv_status == NVML_SUCCESS) {
      metric_family_append(&fams[FAM_GPU_MEMORY_USAGE], NULL, NULL,
                           (value_t){.up_down = (int64_t)meminfo.used}, &m);
      metric_family_append(&fams[FAM_GPU_MEMORY_LIMIT], NULL, NULL,
                           (value_t){.up_down = (int64_t)meminfo.total}, &m);
      if (meminfo.total > 0) {
        gauge_t ratio = ((gauge_t)meminfo.used) / ((gauge_t)meminfo.total);
        metric_family_append(&fams[FAM_GPU_MEMORY_UTILIZATION], NULL, NULL,
                             (value_t){.gauge = ratio}, &m);
      }
    }

    nvmlUtilization_t utilization;
    TRYOPT(nvmlDeviceGetUtilizationRates(dev, &utilization))
    if (nv_status == NVML_SUCCESS) {
      metric_family_append(&fams[FAM_GPU_UTILIZATION], label_task, "general",
                           (value_t){.gauge = utilization.gpu / 100.0}, &m);
    }

    unsigned int sm_clk_mhz;
    TRYOPT(nvmlDeviceGetClockInfo(dev, NVML_CLOCK_SM, &sm_clk_mhz))
    if (nv_status == NVML_SUCCESS) {
      metric_family_append(&fams[FAM_FREQUENCY], label_frequency_domain,
                           "multiprocessor",
                           (value_t){.gauge = 1e6 * sm_clk_mhz}, &m_hw);
    }

    unsigned int mem_clk_mhz;
    TRYOPT(nvmlDeviceGetClockInfo(dev, NVML_CLOCK_MEM, &mem_clk_mhz))
    if (nv_status == NVML_SUCCESS) {
      metric_family_append(&fams[FAM_FREQUENCY], label_frequency_domain,
                           "memory", (value_t){.gauge = 1e6 * mem_clk_mhz},
                           &m_hw);
    }

    // NVML reports the fan speed as a percentage of its maximum speed.
    unsigned int fan_speed;
    TRYOPT(nvmlDeviceGetFanSpeed(dev, &fan_speed))
    if (nv_status == NVML_SUCCESS) {
      metric_family_append(&fams[FAM_FAN_SPEED_RATIO], NULL, NULL,
                           (value_t){.gauge = fan_speed / 100.0}, &m_hw);
    }

    unsigned int core_temp;
    TRYOPT(nvmlDeviceGetTemperature(dev, NVML_TEMPERATURE_GPU, &core_temp))
    if (nv_status == NVML_SUCCESS) {
      metric_family_append(&fams[FAM_TEMPERATURE], label_sensor_location, "gpu",
                           (value_t){.gauge = core_temp}, &m_hw);
    }

    unsigned int power_mW;
    TRYOPT(nvmlDeviceGetPowerUsage(dev, &power_mW))
    if (nv_status == NVML_SUCCESS) {
      metric_family_append(&fams[FAM_POWER], NULL, NULL,
                           (value_t){.gauge = 1e-3 * power_mW}, &m_hw);
    }

    // Supported on Volta and newer GPUs.
    unsigned long long energy_mJ;
    TRYOPT(nvmlDeviceGetTotalEnergyConsumption(dev, &energy_mJ))
    if (nv_status == NVML_SUCCESS) {
      metric_family_append(&fams[FAM_ENERGY], NULL, NULL,
                           (value_t){.counter_fp = 1e-3 * energy_mJ}, &m_hw);
    }

    metric_reset(&m);
    metric_reset(&m_hw);
    continue;

  // Failures here indicate transient errors or removal of GPU. In either
  // case it will either be resolved or the GPU will no longer be enumerated
  // the next time round.
  CATCH:
    WARNING(PLUGIN_NAME ": NVML call \"%s\" failed (%d) on dev at index %u!",
            nv_errline, nv_status, ix);
    metric_reset(&m);
    metric_reset(&m_hw);
    continue;
  }

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(fams); i++) {
    int status = plugin_dispatch_metric_family(&fams[i]);
    if (status != 0) {
      ERROR(PLUGIN_NAME ": plugin_dispatch_metric_family failed: %s",
            STRERROR(status));
    }
    metric_family_metric_reset(&fams[i]);
  }

  return 0;

// Failures here indicate serious misconfiguration; we bail out totally.
CATCH_NOCOUNT:
  ERROR(PLUGIN_NAME ": Failed to enumerate NVIDIA GPUs (\"%s\" returned %d)",
        nv_errline, nv_status);
  return -1;
}

void module_register(void) {
  plugin_register_init(PLUGIN_NAME, nvml_init);
  plugin_register_config(PLUGIN_NAME, nvml_config, config_keys, n_config_keys);
  plugin_register_read(PLUGIN_NAME, nvml_read);
  plugin_register_shutdown(PLUGIN_NAME, nvml_shutdown);
}
