/**
 * collectd - src/smart.c
 * Copyright (C) 2014       Vincent Bernat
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
 *   Vincent Bernat <vbe at exoscale.ch>
 *   Maciej Fijalkowski <maciej.fijalkowski@intel.com>
 *   Bartlomiej Kotlowski <bartlomiej.kotlowski@intel.com>
 *   Slawomir Strehlau <slawomir.strehlau@intel.com>
 **/

#include "collectd.h"

#include "plugin.h"
#include "utils/common/common.h"
#include "utils/ignorelist/ignorelist.h"

#include <atasmart.h>
#include <libudev.h>
#include <sys/ioctl.h>

#include "intel-nvme.h"
#include "nvme.h"

#ifdef HAVE_SYS_CAPABILITY_H
#include <sys/capability.h>
#endif

#define NVME_SMART_CDW10(numdl) (((((numdl) >> 2) - 1) << 16) | 0x00000002)
#define NVME_MSG_PAD 4096

/*
 * In Linux >= 5.2, NVME_IOCTL_ADMIN_CMD directly maps user buffers to PCIe
 * DMA PRPs without an intermediate bounce buffer. Many NVMe controllers
 * transfer data in full hardware block granularities (512 or 4096 bytes),
 * ignoring sub-block data_len values and corrupting memory on the stack.
 * Allocating a full 4K buffer for all NVMe payloads matches nvme-cli /
 * libnvme and guarantees that controller transfers never exceed buffer bounds.
 */
typedef union {
  /* "raw" must be the first member: GCC >= 15 zeroes only the first member of a
   * union when "{0}" is used for initialization, the remaining bytes are not
   * initialized. */
  uint8_t raw[NVME_MSG_PAD];
  __le16 vid;
  union nvme_smart_log smart_log;
  struct nvme_additional_smart_log additional_smart_log;
} nvme_buffer_t;
struct nvme_admin_cmd {
  __u8 opcode;
  __u8 rsvd1[3];
  __u32 nsid;
  __u8 rsvd2[16];
  __u64 addr;
  __u8 rsvd3[4];
  __u32 data_len;
  __u32 cdw10;
  __u32 cdw11;
  __u8 rsvd4[24];
};

#define NVME_IOCTL_ADMIN_CMD _IOWR('N', 0x41, struct nvme_admin_cmd)

#define PLUGIN_NAME "smart"

/* NVMe "data units" are thousands of 512 byte blocks. */
#define NVME_DATA_UNIT_BYTES 512000
/* Intel's NAND and host bytes written counters count 32 MiB units. */
#define INTEL_BYTES_WRITTEN_UNIT (UINT64_C(32) << 20)
/* Temperatures are reported in Kelvin. */
#define KELVIN_OFFSET 273.15

static char const *const label_id = "hw.id";
static char const *const label_name = "hw.name";
static char const *const label_model = "hw.model";
static char const *const label_vendor = "hw.vendor";
static char const *const label_serial_number = "hw.serial_number";
static char const *const label_type = "hw.type";
static char const *const label_sensor_location = "hw.sensor_location";
static char const *const label_smart_attribute =
    "hw.physical_disk.smart_attribute";
static char const *const label_disk_state = "hw.physical_disk.state";
static char const *const label_error_type = "error.type";
static char const *const label_direction = "disk.io.direction";
static char const *const label_warning = "warning";
static char const *const label_level = "level";
static char const *const label_stat = "stat";

enum {
  FAM_SMART,
  FAM_TEMPERATURE,
  FAM_POWER_ON_TIME,
  FAM_POWER_CYCLES,
  FAM_BAD_SECTORS,
  FAM_ERRORS,
  FAM_IO,
  FAM_OPERATIONS,
  FAM_ENDURANCE_UTILIZATION,
  FAM_NVME_AVAILABLE_SPARE,
  FAM_NVME_AVAILABLE_SPARE_THRESHOLD,
  FAM_NVME_CRITICAL_WARNING,
  FAM_NVME_ENDURANCE_GROUP_CRITICAL_WARNING,
  FAM_NVME_TEMPERATURE_TIME,
  FAM_NVME_THERMAL_MANAGEMENT_TRANSITIONS,
  FAM_NVME_THERMAL_MANAGEMENT_TIME,
  FAM_NVME_BUSY_TIME,
  FAM_NVME_UNSAFE_SHUTDOWNS,
  FAM_NVME_ERROR_LOG_ENTRIES,
  FAM_NVME_WEAR_LEVELING,
  FAM_NVME_TIMED_WORKLOAD_MEDIA_WEAR,
  FAM_NVME_TIMED_WORKLOAD_HOST_READS,
  FAM_NVME_TIMED_WORKLOAD_TIME,
  FAM_NVME_THERMAL_THROTTLE_RATIO,
  FAM_NVME_THERMAL_THROTTLE_EVENTS,
  FAM_NVME_NAND_WRITTEN,
  FAM_NVME_HOST_WRITTEN,
  FAM_MAX,
};

static metric_family_t const fams_template[FAM_MAX] = {
    [FAM_SMART] =
        {
            .name = "hw.physical_disk.smart",
            .help = "Normalized value of the S.M.A.R.T. attribute.",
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
    [FAM_POWER_ON_TIME] =
        {
            .name = "hw.physical_disk.power_on_time",
            .help = "Time the disk has been powered on.",
            .unit = "s",
            .type = METRIC_TYPE_COUNTER_FP,
        },
    [FAM_POWER_CYCLES] =
        {
            .name = "hw.physical_disk.power_cycles",
            .help = "Number of power cycles of the disk.",
            .unit = "{cycle}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_BAD_SECTORS] =
        {
            .name = "hw.physical_disk.bad_sectors",
            .help = "Number of reallocated and pending sectors.",
            .unit = "{sector}",
            .type = METRIC_TYPE_UP_DOWN,
        },
    [FAM_ERRORS] =
        {
            .name = "hw.errors",
            .help = "Number of errors encountered by the disk.",
            .unit = "{error}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_IO] =
        {
            .name = "hw.physical_disk.io",
            .help = "Bytes read from and written to the disk by the host.",
            .unit = "By",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_OPERATIONS] =
        {
            .name = "hw.physical_disk.operations",
            .help = "Read and write commands completed by the controller.",
            .unit = "{operation}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_ENDURANCE_UTILIZATION] =
        {
            .name = "hw.physical_disk.endurance_utilization",
            .help = "Endurance remaining for this SSD disk.",
            .unit = "1",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_NVME_AVAILABLE_SPARE] =
        {
            .name = "hw.physical_disk.nvme.available_spare",
            .help = "Fraction of the remaining spare capacity.",
            .unit = "1",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_NVME_AVAILABLE_SPARE_THRESHOLD] =
        {
            .name = "hw.physical_disk.nvme.available_spare.threshold",
            .help = "Available spare below which a critical warning is raised.",
            .unit = "1",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_NVME_CRITICAL_WARNING] =
        {
            .name = "hw.physical_disk.nvme.critical_warning",
            .help = "Critical warnings of the controller: 1 if the warning is "
                    "active, 0 otherwise.",
            .unit = "1",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_NVME_ENDURANCE_GROUP_CRITICAL_WARNING] =
        {
            .name = "hw.physical_disk.nvme.endurance_group_critical_warning",
            .help = "Critical warnings of any endurance group: 1 if the "
                    "warning is active, 0 otherwise.",
            .unit = "1",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_NVME_TEMPERATURE_TIME] =
        {
            .name = "hw.physical_disk.nvme.temperature_time",
            .help = "Time the composite temperature was at or above the "
                    "warning or critical threshold.",
            .unit = "s",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_NVME_THERMAL_MANAGEMENT_TRANSITIONS] =
        {
            .name = "hw.physical_disk.nvme.thermal_management.transitions",
            .help = "Number of transitions into the thermal management "
                    "temperature level.",
            .unit = "{transition}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_NVME_THERMAL_MANAGEMENT_TIME] =
        {
            .name = "hw.physical_disk.nvme.thermal_management.time",
            .help = "Time spent in the thermal management temperature level.",
            .unit = "s",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_NVME_BUSY_TIME] =
        {
            .name = "hw.physical_disk.nvme.busy_time",
            .help = "Time the controller was busy with I/O commands.",
            .unit = "s",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_NVME_UNSAFE_SHUTDOWNS] =
        {
            .name = "hw.physical_disk.nvme.unsafe_shutdowns",
            .help = "Number of unsafe shutdowns.",
            .unit = "{shutdown}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_NVME_ERROR_LOG_ENTRIES] =
        {
            .name = "hw.physical_disk.nvme.error_log_entries",
            .help = "Number of error information log entries.",
            .unit = "{entry}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_NVME_WEAR_LEVELING] =
        {
            .name = "hw.physical_disk.nvme.wear_leveling",
            .help = "Erase cycles of the NAND blocks.",
            .unit = "{cycle}",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_NVME_TIMED_WORKLOAD_MEDIA_WEAR] =
        {
            .name = "hw.physical_disk.nvme.timed_workload.media_wear",
            .help = "Media wear since the workload timer was reset.",
            .unit = "1",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_NVME_TIMED_WORKLOAD_HOST_READS] =
        {
            .name = "hw.physical_disk.nvme.timed_workload.host_reads",
            .help = "Fraction of I/O operations that were reads since the "
                    "workload timer was reset.",
            .unit = "1",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_NVME_TIMED_WORKLOAD_TIME] =
        {
            .name = "hw.physical_disk.nvme.timed_workload.time",
            .help = "Time since the workload timer was reset.",
            .unit = "s",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_NVME_THERMAL_THROTTLE_RATIO] =
        {
            .name = "hw.physical_disk.nvme.thermal_throttle.ratio",
            .help = "Current thermal throttling.",
            .unit = "1",
            .type = METRIC_TYPE_GAUGE,
        },
    [FAM_NVME_THERMAL_THROTTLE_EVENTS] =
        {
            .name = "hw.physical_disk.nvme.thermal_throttle.events",
            .help = "Number of thermal throttling events.",
            .unit = "{event}",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_NVME_NAND_WRITTEN] =
        {
            .name = "hw.physical_disk.nvme.nand_written",
            .help = "Bytes written to the NAND media.",
            .unit = "By",
            .type = METRIC_TYPE_COUNTER,
        },
    [FAM_NVME_HOST_WRITTEN] =
        {
            .name = "hw.physical_disk.nvme.host_written",
            .help = "Bytes written to the disk by the host.",
            .unit = "By",
            .type = METRIC_TYPE_COUNTER,
        },
};

/* smart_disk_t holds the template metrics of one disk. "m_disk" carries the
 * labels identifying the disk, "m_hw" additionally carries the "hw.type" label
 * that the generic "hw.*" metrics require. */
typedef struct {
  char const *id;
  metric_t m_disk;
  metric_t m_hw;
} smart_disk_t;

static const char *config_keys[] = {"Disk", "IgnoreSelected", "IgnoreSleepMode",
                                    "UseSerial"};

static int config_keys_num = STATIC_ARRAY_SIZE(config_keys);

static ignorelist_t *ignorelist;
static bool ignore_sleep_mode;
static bool use_serial;

static int smart_config(const char *key, const char *value) {
  if (ignorelist == NULL)
    ignorelist = ignorelist_create(/* invert = */ 1);
  if (ignorelist == NULL)
    return 1;

  if (strcasecmp("Disk", key) == 0) {
    ignorelist_add(ignorelist, value);
  } else if (strcasecmp("IgnoreSelected", key) == 0) {
    ignorelist_set_invert(ignorelist, !IS_TRUE(value));
  } else if (strcasecmp("IgnoreSleepMode", key) == 0) {
    ignore_sleep_mode = IS_TRUE(value);
  } else if (strcasecmp("UseSerial", key) == 0) {
    use_serial = IS_TRUE(value);
  } else {
    return -1;
  }

  return 0;
} /* int smart_config */

static void smart_append(metric_family_t *fam, metric_t const *templ,
                         char const *lname, char const *lvalue, value_t v) {
  int status = metric_family_append(fam, lname, lvalue, v, templ);
  if (status != 0) {
    ERROR(PLUGIN_NAME ": metric_family_append(\"%s\") failed: %s", fam->name,
          STRERROR(status));
  }
}

static void smart_append_gauge(metric_family_t *fam, metric_t const *templ,
                               char const *lname, char const *lvalue,
                               gauge_t g) {
  smart_append(fam, templ, lname, lvalue, (value_t){.gauge = g});
}

static void smart_append_counter(metric_family_t *fam, metric_t const *templ,
                                 char const *lname, char const *lvalue,
                                 counter_t c) {
  smart_append(fam, templ, lname, lvalue, (value_t){.counter = c});
}

/* saturating_mul multiplies a and b, returning UINT64_MAX on overflow. */
static inline uint64_t saturating_mul(uint64_t a, uint64_t b) {
  if ((b != 0) && (a > (UINT64_MAX / b))) {
    return UINT64_MAX;
  }
  return a * b;
}

typedef struct {
  smart_disk_t const *disk;
  metric_family_t *fams;
} smart_attribute_ctx_t;

static void handle_attribute(SkDisk *d, const SkSmartAttributeParsedData *a,
                             void *userdata) {
  smart_attribute_ctx_t const *ctx = userdata;

  if (!a->current_value_valid)
    return;

  smart_append_gauge(&ctx->fams[FAM_SMART], &ctx->disk->m_disk,
                     label_smart_attribute, a->name, (gauge_t)a->current_value);

  if (a->threshold_valid && a->current_value <= a->threshold) {
    notification_t notif = {
        .severity = NOTIF_WARNING,
        .time = cdtime(),
        .plugin = PLUGIN_NAME,
        .type = "smart_attribute",
    };
    sstrncpy(notif.host, hostname_g, sizeof(notif.host));
    sstrncpy(notif.plugin_instance, ctx->disk->id,
             sizeof(notif.plugin_instance));
    sstrncpy(notif.type_instance, a->name, sizeof(notif.type_instance));
    ssnprintf(notif.message, sizeof(notif.message),
              "attribute %s is below allowed threshold (%d < %d)", a->name,
              a->current_value, a->threshold);

    plugin_dispatch_notification(&notif);
  }
}

/* le_to_counter converts a little endian integer of arbitrary size to a
 * counter_t, saturating at UINT64_MAX. */
static inline counter_t le_to_counter(uint8_t const *data, size_t sz) {
  counter_t c = 0;

  for (size_t i = 0; i < sz; i++) {
    if (i >= 8) {
      if (data[i] != 0) {
        return UINT64_MAX;
      } else {
        continue;
      }
    }

    assert(i < 8);
    c |= ((counter_t)data[i]) << (8 * i);
  }

  return c;
}

static inline uint16_t le16_to_cpu(__le16 x) {
  return le16toh((__force __u16)x);
}

static inline uint32_t le32_to_cpu(__le32 x) {
  return le32toh((__force __u32)x);
}

static void smart_append_kelvin(metric_family_t *fam, metric_t const *templ,
                                char const *location, uint16_t kelvin) {
  /* A value of zero indicates that the sensor is not implemented. */
  if (kelvin == 0) {
    return;
  }
  smart_append_gauge(fam, templ, label_sensor_location, location,
                     ((gauge_t)kelvin) - KELVIN_OFFSET);
}

static int get_vendor_id(const char *dev) {
  nvme_buffer_t buffer = {0};

  int fd = open(dev, O_RDONLY);
  if (fd < 0) {
    ERROR(PLUGIN_NAME ": open(\"%s\") failed: %s", dev, STRERRNO);
    return fd;
  }

  int err = ioctl(fd, NVME_IOCTL_ADMIN_CMD,
                  &(struct nvme_admin_cmd){.opcode = NVME_ADMIN_IDENTIFY,
                                           .nsid = 0,
                                           .addr = (unsigned long)&buffer.vid,
                                           .data_len = sizeof(buffer.vid),
                                           .cdw10 = 1,
                                           .cdw11 = 0});

  if (err < 0) {
    ERROR(PLUGIN_NAME ": ioctl(NVME_IOCTL_ADMIN_CMD) failed: %s", STRERRNO);
    close(fd);
    return err;
  }

  close(fd);
  return (int)le16_to_cpu(buffer.vid);
}

static int smart_read_nvme_disk(const char *dev, smart_disk_t const *disk,
                                metric_family_t *fams) {
  nvme_buffer_t buffer = {0};

  int fd = open(dev, O_RDONLY);
  if (fd < 0) {
    ERROR(PLUGIN_NAME ": open(\"%s\") failed: %s", dev, STRERRNO);
    return fd;
  }

  /**
   * Prepare Get Log Page command
   * Fill following fields (see NVMe 2.1 spec, section 5.1.12)
   * - Number of DWORDS (bits 31:16) - 0's based value.
   *   This means that the value will be 0x7F for a 512 byte structure (0x80
   * DWORD)
   * - Log Page Indentifier (bits 7:0) - for SMART the id is 0x02
   */

  int status = ioctl(fd, NVME_IOCTL_ADMIN_CMD,
                     &(struct nvme_admin_cmd){
                         .opcode = NVME_ADMIN_GET_LOG_PAGE,
                         .nsid = NVME_NSID_ALL,
                         .addr = (unsigned long)&buffer.smart_log,
                         .data_len = sizeof(buffer.smart_log),
                         .cdw10 = NVME_SMART_CDW10(sizeof(buffer.smart_log))});
  close(fd);
  if (status < 0) {
    ERROR(PLUGIN_NAME ": ioctl(NVME_IOCTL_ADMIN_CMD) failed: %s", STRERRNO);
    return status;
  }
  /* A positive return value is the NVMe status of a failed command. */
  if (status > 0) {
    ERROR(PLUGIN_NAME ": Reading the SMART log of \"%s\" failed with NVMe "
                      "status %#x.",
          dev, (unsigned int)status);
    return -1;
  }

  metric_t const *m = &disk->m_disk;
  metric_t const *m_hw = &disk->m_hw;
  union nvme_smart_log const *sl = &buffer.smart_log;

  /* Critical Warning, see NVMe Base Specification, Figure "SMART / Health
   * Information Log Page". */
  struct {
    char const *name;
    uint8_t mask;
  } const critical_warnings[] = {
      {"spare", 0x01},     {"temperature", 0x02},     {"reliability", 0x04},
      {"read_only", 0x08}, {"volatile_backup", 0x10}, {"pmr", 0x20},
  };
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(critical_warnings); i++) {
    smart_append_gauge(
        &fams[FAM_NVME_CRITICAL_WARNING], m, label_warning,
        critical_warnings[i].name,
        (sl->data.critical_warning & critical_warnings[i].mask) ? 1 : 0);
  }

  struct {
    char const *name;
    uint8_t mask;
  } const endurance_group_warnings[] = {
      {"spare", 0x01},
      {"reliability", 0x04},
      {"read_only", 0x08},
  };
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(endurance_group_warnings); i++) {
    smart_append_gauge(
        &fams[FAM_NVME_ENDURANCE_GROUP_CRITICAL_WARNING], m, label_warning,
        endurance_group_warnings[i].name,
        (sl->data.endu_grp_crit_warn_sumry & endurance_group_warnings[i].mask)
            ? 1
            : 0);
  }

  uint16_t composite_temp =
      (uint16_t)(sl->data.temperature[0] | (sl->data.temperature[1] << 8));
  smart_append_kelvin(&fams[FAM_TEMPERATURE], m_hw, "composite",
                      composite_temp);
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(sl->data.temp_sensor); i++) {
    char location[16];
    ssnprintf(location, sizeof(location), "%zu", i + 1);
    smart_append_kelvin(&fams[FAM_TEMPERATURE], m_hw, location,
                        le16_to_cpu(sl->data.temp_sensor[i]));
  }

  smart_append_gauge(&fams[FAM_NVME_AVAILABLE_SPARE], m, NULL, NULL,
                     ((gauge_t)sl->data.avail_spare) / 100.0);
  smart_append_gauge(&fams[FAM_NVME_AVAILABLE_SPARE_THRESHOLD], m, NULL, NULL,
                     ((gauge_t)sl->data.spare_thresh) / 100.0);

  /* "Percentage Used" may exceed 100 when the endurance is exhausted. */
  gauge_t remaining = 1.0 - ((gauge_t)sl->data.percent_used) / 100.0;
  if (remaining < 0) {
    remaining = 0;
  }
  smart_append_gauge(&fams[FAM_ENDURANCE_UTILIZATION], m, label_disk_state,
                     "remaining", remaining);

  /* Warning and critical composite temperature times are in minutes. */
  smart_append_counter(&fams[FAM_NVME_TEMPERATURE_TIME], m, label_level,
                       "warning",
                       (counter_t)le32_to_cpu(sl->data.warning_temp_time) * 60);
  smart_append_counter(
      &fams[FAM_NVME_TEMPERATURE_TIME], m, label_level, "critical",
      (counter_t)le32_to_cpu(sl->data.critical_comp_time) * 60);

  /* Thermal management times are in seconds. */
  smart_append_counter(&fams[FAM_NVME_THERMAL_MANAGEMENT_TRANSITIONS], m,
                       label_level, "1",
                       le32_to_cpu(sl->data.thm_temp1_trans_count));
  smart_append_counter(&fams[FAM_NVME_THERMAL_MANAGEMENT_TRANSITIONS], m,
                       label_level, "2",
                       le32_to_cpu(sl->data.thm_temp2_trans_count));
  smart_append_counter(&fams[FAM_NVME_THERMAL_MANAGEMENT_TIME], m, label_level,
                       "1", le32_to_cpu(sl->data.thm_temp1_total_time));
  smart_append_counter(&fams[FAM_NVME_THERMAL_MANAGEMENT_TIME], m, label_level,
                       "2", le32_to_cpu(sl->data.thm_temp2_total_time));

  smart_append_counter(
      &fams[FAM_IO], m, label_direction, "read",
      saturating_mul(le_to_counter(sl->data.data_units_read,
                                   sizeof(sl->data.data_units_read)),
                     NVME_DATA_UNIT_BYTES));
  smart_append_counter(
      &fams[FAM_IO], m, label_direction, "write",
      saturating_mul(le_to_counter(sl->data.data_units_written,
                                   sizeof(sl->data.data_units_written)),
                     NVME_DATA_UNIT_BYTES));
  smart_append_counter(&fams[FAM_OPERATIONS], m, label_direction, "read",
                       le_to_counter(sl->data.host_commands_read,
                                     sizeof(sl->data.host_commands_read)));
  smart_append_counter(&fams[FAM_OPERATIONS], m, label_direction, "write",
                       le_to_counter(sl->data.host_commands_written,
                                     sizeof(sl->data.host_commands_written)));

  /* Controller busy time is in minutes. */
  smart_append_counter(
      &fams[FAM_NVME_BUSY_TIME], m, NULL, NULL,
      saturating_mul(le_to_counter(sl->data.ctrl_busy_time,
                                   sizeof(sl->data.ctrl_busy_time)),
                     60));
  smart_append_counter(
      &fams[FAM_POWER_CYCLES], m, NULL, NULL,
      le_to_counter(sl->data.power_cycles, sizeof(sl->data.power_cycles)));
  /* Power on hours. */
  smart_append(&fams[FAM_POWER_ON_TIME], m, NULL, NULL,
               (value_t){.counter_fp = ((double)le_to_counter(
                                           sl->data.power_on_hours,
                                           sizeof(sl->data.power_on_hours))) *
                                       3600.0});
  smart_append_counter(&fams[FAM_NVME_UNSAFE_SHUTDOWNS], m, NULL, NULL,
                       le_to_counter(sl->data.unsafe_shutdowns,
                                     sizeof(sl->data.unsafe_shutdowns)));
  smart_append_counter(
      &fams[FAM_ERRORS], m_hw, label_error_type, "media",
      le_to_counter(sl->data.media_errors, sizeof(sl->data.media_errors)));
  smart_append_counter(&fams[FAM_NVME_ERROR_LOG_ENTRIES], m, NULL, NULL,
                       le_to_counter(sl->data.num_err_log_entries,
                                     sizeof(sl->data.num_err_log_entries)));

  return 0;
}

static int smart_read_nvme_intel_disk(const char *dev, smart_disk_t const *disk,
                                      metric_family_t *fams) {
  int fd = open(dev, O_RDONLY);
  if (fd < 0) {
    ERROR(PLUGIN_NAME ": open(\"%s\") failed: %s", dev, STRERRNO);
    return fd;
  }

  /**
   * Prepare Get Log Page command
   * - Additional SMART Attributes (Log Identfiter CAh)
   */
  nvme_buffer_t buffer = {0};
  int status = ioctl(fd, NVME_IOCTL_ADMIN_CMD,
                     &(struct nvme_admin_cmd){
                         .opcode = NVME_ADMIN_GET_LOG_PAGE,
                         .nsid = NVME_NSID_ALL,
                         .addr = (unsigned long)&buffer.additional_smart_log,
                         .data_len = sizeof(buffer.additional_smart_log),
                         .cdw10 = NVME_SMART_INTEL_CDW10,
                     });

  close(fd);
  fd = -1;

  if (status < 0) {
    ERROR(PLUGIN_NAME ": ioctl(NVME_IOCTL_ADMIN_CMD) failed: %s", STRERRNO);
    return status;
  }
  /* A positive return value is the NVMe status of a failed command. */
  if (status > 0) {
    ERROR(PLUGIN_NAME ": Reading the Intel SMART log of \"%s\" failed with "
                      "NVMe status %#x.",
          dev, (unsigned int)status);
    return -1;
  }

  metric_t const *m_disk = &disk->m_disk;
  metric_t const *m_hw = &disk->m_hw;
  struct nvme_additional_smart_log const *il = &buffer.additional_smart_log;

  struct {
    char const *error_type;
    struct nvme_additional_smart_log_item const *item;
  } const errors[] = {
      {"program_fail", &il->program_fail_cnt},
      {"erase_fail", &il->erase_fail_cnt},
      {"end_to_end", &il->e2e_err_cnt},
      {"crc", &il->crc_err_cnt},
      {"retry_buffer_overflow", &il->retry_buffer_overflow_cnt},
      {"pll_lock_loss", &il->pll_lock_loss_cnt},
  };
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(errors); i++) {
    smart_append_counter(
        &fams[FAM_ERRORS], m_hw, label_error_type, errors[i].error_type,
        le_to_counter(errors[i].item->raw, sizeof(errors[i].item->raw)));
  }

  smart_append_gauge(&fams[FAM_NVME_WEAR_LEVELING], m_disk, label_stat, "min",
                     le16_to_cpu(il->wear_leveling_cnt.wear_level.min));
  smart_append_gauge(&fams[FAM_NVME_WEAR_LEVELING], m_disk, label_stat, "max",
                     le16_to_cpu(il->wear_leveling_cnt.wear_level.max));
  smart_append_gauge(&fams[FAM_NVME_WEAR_LEVELING], m_disk, label_stat, "avg",
                     le16_to_cpu(il->wear_leveling_cnt.wear_level.avg));

  /* Media wear is reported in 1/1024 of a percent. */
  smart_append_gauge(
      &fams[FAM_NVME_TIMED_WORKLOAD_MEDIA_WEAR], m_disk, NULL, NULL,
      ((gauge_t)le_to_counter(il->timed_workload_media_wear.raw,
                              sizeof(il->timed_workload_media_wear.raw))) /
          (1024.0 * 100.0));
  /* Host reads are reported in percent. */
  smart_append_gauge(
      &fams[FAM_NVME_TIMED_WORKLOAD_HOST_READS], m_disk, NULL, NULL,
      ((gauge_t)le_to_counter(il->timed_workload_host_reads.raw,
                              sizeof(il->timed_workload_host_reads.raw))) /
          100.0);
  /* The workload timer is reported in minutes. The host can reset it, so it is
   * reported as a gauge rather than a counter. */
  smart_append_gauge(
      &fams[FAM_NVME_TIMED_WORKLOAD_TIME], m_disk, NULL, NULL,
      ((gauge_t)le_to_counter(il->timed_workload_timer.raw,
                              sizeof(il->timed_workload_timer.raw))) *
          60.0);

  smart_append_gauge(
      &fams[FAM_NVME_THERMAL_THROTTLE_RATIO], m_disk, NULL, NULL,
      ((gauge_t)il->thermal_throttle_status.thermal_throttle.pct) / 100.0);
  smart_append_counter(
      &fams[FAM_NVME_THERMAL_THROTTLE_EVENTS], m_disk, NULL, NULL,
      le32_to_cpu(il->thermal_throttle_status.thermal_throttle.count));

  smart_append_counter(
      &fams[FAM_NVME_NAND_WRITTEN], m_disk, NULL, NULL,
      saturating_mul(le_to_counter(il->nand_bytes_written.raw,
                                   sizeof(il->nand_bytes_written.raw)),
                     INTEL_BYTES_WRITTEN_UNIT));
  smart_append_counter(
      &fams[FAM_NVME_HOST_WRITTEN], m_disk, NULL, NULL,
      saturating_mul(le_to_counter(il->host_bytes_written.raw,
                                   sizeof(il->host_bytes_written.raw)),
                     INTEL_BYTES_WRITTEN_UNIT));

  return 0;
}

static void smart_read_sata_disk(SkDisk *d, smart_disk_t const *disk,
                                 metric_family_t *fams) {
  char const *id = disk->id;

  SkBool available = FALSE;
  if (sk_disk_identify_is_available(d, &available) < 0 || !available) {
    ERROR(PLUGIN_NAME ": disk %s cannot be identified.", id);
    return;
  }

  if (sk_disk_smart_is_available(d, &available) < 0 || !available) {
    INFO(PLUGIN_NAME ": disk %s has no SMART support.", id);
    return;
  }

  if (!ignore_sleep_mode) {
    SkBool awake = FALSE;
    if (sk_disk_check_sleep_mode(d, &awake) < 0 || !awake) {
      DEBUG(PLUGIN_NAME ": disk %s is sleeping.", id);
      return;
    }
  }

  if (sk_disk_smart_read_data(d) < 0) {
    ERROR(PLUGIN_NAME ": unable to get SMART data for disk %s.", id);
    return;
  }

  if (sk_disk_smart_parse(d, &(SkSmartParsedData const *){NULL}) < 0) {
    ERROR(PLUGIN_NAME ": unable to parse SMART data for disk %s.", id);
    return;
  }

  /* Get some specific values */
  uint64_t value;
  if (sk_disk_smart_get_power_on(d, &value) >= 0) {
    smart_append(&fams[FAM_POWER_ON_TIME], &disk->m_disk, NULL, NULL,
                 (value_t){.counter_fp = ((double)value) / 1000.0});
  } else {
    WARNING(PLUGIN_NAME ": unable to get milliseconds since power on for %s.",
            id);
  }

  if (sk_disk_smart_get_power_cycle(d, &value) >= 0) {
    smart_append_counter(&fams[FAM_POWER_CYCLES], &disk->m_disk, NULL, NULL,
                         (counter_t)value);
  } else {
    WARNING(PLUGIN_NAME ": unable to get number of power cycles for %s.", id);
  }

  if (sk_disk_smart_get_bad(d, &value) >= 0) {
    smart_append(&fams[FAM_BAD_SECTORS], &disk->m_disk, NULL, NULL,
                 (value_t){.up_down = (int64_t)value});
  } else {
    WARNING(PLUGIN_NAME ": unable to get number of bad sectors for %s.", id);
  }

  /* libatasmart reports the temperature in milli-Kelvin. */
  if (sk_disk_smart_get_temperature(d, &value) >= 0) {
    smart_append_gauge(&fams[FAM_TEMPERATURE], &disk->m_hw, NULL, NULL,
                       ((gauge_t)value) / 1000. - KELVIN_OFFSET);
  } else {
    WARNING(PLUGIN_NAME ": unable to get temperature for %s.", id);
  }

  /* Grab all attributes */
  smart_attribute_ctx_t ctx = {
      .disk = disk,
      .fams = fams,
  };
  if (sk_disk_smart_parse_attributes(d, handle_attribute, &ctx) < 0) {
    ERROR(PLUGIN_NAME ": unable to handle SMART attributes for %s.", id);
  }
}

/* smart_disk_init initializes the template metrics of a disk. The "hw.id"
 * label is the disk's kernel name, or its serial number if "UseSerial" is
 * enabled and the serial number is available. */
static int smart_disk_init(smart_disk_t *disk, char const *name,
                           char const *serial, char const *model,
                           char const *vendor) {
  bool have_serial = (serial != NULL) && (serial[0] != 0);
  disk->id = (use_serial && have_serial) ? serial : name;

  int status = 0;
  metric_t *templates[] = {&disk->m_disk, &disk->m_hw};
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(templates); i++) {
    metric_t *m = templates[i];
    status = status || metric_label_set(m, label_id, disk->id) ||
             metric_label_set(m, label_name, name) ||
             metric_label_set(m, label_serial_number, serial) ||
             metric_label_set(m, label_model, model) ||
             metric_label_set(m, label_vendor, vendor);
  }

  // The "hw.type" label is required by the generic "hw.*" metrics.
  status = status || metric_label_set(&disk->m_hw, label_type, "physical_disk");

  return status;
}

static void smart_disk_reset(smart_disk_t *disk) {
  metric_reset(&disk->m_disk);
  metric_reset(&disk->m_hw);
}

static void smart_handle_disk(const char *dev, const char *serial,
                              const char *model, const char *vendor,
                              metric_family_t *fams) {
  if (dev == NULL) {
    ERROR(PLUGIN_NAME ": dev is NULL.");
    return;
  }

  char const *hw_name = strrchr(dev, '/');
  if (hw_name == NULL) {
    ERROR(PLUGIN_NAME ": unable to extract device name from \"%s\".", dev);
    return;
  }
  hw_name++;

  /* The "Disk" option matches the kernel name ("hw.name"). */
  if (ignorelist_match(ignorelist, hw_name) != 0) {
    DEBUG(PLUGIN_NAME ": ignoring %s.", dev);
    return;
  }

  smart_disk_t disk = {0};
  if (smart_disk_init(&disk, hw_name, serial, model, vendor) != 0) {
    ERROR(PLUGIN_NAME ": setting labels for %s failed.", dev);
    smart_disk_reset(&disk);
    return;
  }

  DEBUG(PLUGIN_NAME ": checking SMART status of %s.", dev);

  if (strstr(dev, "nvme")) {
    int err = smart_read_nvme_disk(dev, &disk, fams);
    if (err) {
      ERROR(PLUGIN_NAME ": smart_read_nvme_disk failed, %d", err);
    } else {
      switch (get_vendor_id(dev)) {
      case INTEL_VENDOR_ID:
        err = smart_read_nvme_intel_disk(dev, &disk, fams);
        if (err) {
          ERROR(PLUGIN_NAME ": smart_read_nvme_intel_disk failed, %d", err);
        }
        break;

      default:
        DEBUG(PLUGIN_NAME ": no support for vendor specific attributes");
        break;
      }
    }
  } else {
    SkDisk *d = NULL;
    if (sk_disk_open(dev, &d) < 0) {
      ERROR(PLUGIN_NAME ": unable to open %s.", dev);
    } else {
      smart_read_sata_disk(d, &disk, fams);
      sk_disk_free(d);
    }
  }

  smart_disk_reset(&disk);
}

static int smart_read(void) {
  /* Use udev to get a list of disks */
  struct udev *handle_udev = udev_new();
  if (!handle_udev) {
    ERROR(PLUGIN_NAME ": unable to initialize udev.");
    return -1;
  }

  struct udev_enumerate *enumerate = udev_enumerate_new(handle_udev);
  if (enumerate == NULL) {
    ERROR(PLUGIN_NAME ": udev_enumerate_new failed.");
    udev_unref(handle_udev);
    return -1;
  }

  udev_enumerate_add_match_subsystem(enumerate, "block");
  udev_enumerate_add_match_property(enumerate, "DEVTYPE", "disk");
  udev_enumerate_scan_devices(enumerate);

  struct udev_list_entry *devices = udev_enumerate_get_list_entry(enumerate);
  if (devices == NULL) {
    ERROR(PLUGIN_NAME ": udev returned an empty list of devices.");
    udev_enumerate_unref(enumerate);
    udev_unref(handle_udev);
    return -1;
  }

  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  struct udev_list_entry *dev_list_entry = NULL;
  udev_list_entry_foreach(dev_list_entry, devices) {
    const char *path = udev_list_entry_get_name(dev_list_entry);
    struct udev_device *dev = udev_device_new_from_syspath(handle_udev, path);
    if (dev == NULL) {
      ERROR(PLUGIN_NAME ": udev_device_new_from_syspath(\"%s\") failed.", path);
      continue;
    }

    smart_handle_disk(udev_device_get_devnode(dev),
                      udev_device_get_property_value(dev, "ID_SERIAL_SHORT"),
                      udev_device_get_property_value(dev, "ID_MODEL"),
                      udev_device_get_property_value(dev, "ID_VENDOR"), fams);

    udev_device_unref(dev);
  }

  udev_enumerate_unref(enumerate);
  udev_unref(handle_udev);

  int ret = 0;
  for (size_t i = 0; i < FAM_MAX; i++) {
    int status = plugin_dispatch_metric_family(&fams[i]);
    if (status != 0) {
      ERROR(PLUGIN_NAME ": plugin_dispatch_metric_family failed: %s",
            STRERROR(status));
      if (ret == 0)
        ret = status;
    }
    metric_family_metric_reset(&fams[i]);
  }

  return ret;
} /* int smart_read */

static int smart_init(void) {
#if defined(HAVE_SYS_CAPABILITY_H) && defined(CAP_SYS_RAWIO)
  if (check_capability(CAP_SYS_RAWIO) != 0) {
    if (getuid() == 0)
      WARNING(PLUGIN_NAME ": Running collectd as root, but the "
                          "CAP_SYS_RAWIO capability is missing. The plugin's "
                          "read function will probably fail. Is your init "
                          "system dropping capabilities?");
    else
      WARNING(PLUGIN_NAME
              ": collectd doesn't have the CAP_SYS_RAWIO capability. If you "
              "don't want to run collectd as root, try running \"setcap "
              "cap_sys_rawio=ep\" on the collectd binary.");
  }
#endif
  return 0;
} /* int smart_init */

void module_register(void) {
  plugin_register_config(PLUGIN_NAME, smart_config, config_keys,
                         config_keys_num);
  plugin_register_init(PLUGIN_NAME, smart_init);
  plugin_register_read(PLUGIN_NAME, smart_read);
} /* void module_register */
