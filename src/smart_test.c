/**
 * collectd - src/smart_test.c
 * MIT License
 *
 * Copyright (C) 2020  Intel Corporation. All rights reserved.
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
 *   Bartlomiej Kotlowski <bartlomiej.kotlowski@intel.com>
 *   Slawomir Strehlau <slawomir.strehlau@intel.com>
 **/

#include "smart.c"
#include "testing.h"

#define INTEL_VID 0x8086

int VENDOR_ID = INTEL_VID;
const char *CORRECT_DEV_PATH = "/dev/nvme0n1";
const char *INCORRECT_DEV_PATH = "dev/nvme0nXX";

int ioctl(int __fd, unsigned long int __request, ...) {
  va_list valist;
  va_start(valist, __request);
  struct nvme_admin_cmd *admin_cmd = va_arg(valist, struct nvme_admin_cmd *);
  va_end(valist);
  void *addr = (void *)(unsigned long)admin_cmd->addr;

  if (admin_cmd->opcode == NVME_ADMIN_IDENTIFY) {
    // ioctl asked about vid
    __le16 *vid = (__le16 *)addr;
    *vid = htole16(VENDOR_ID);
    return 0;
  } else if (admin_cmd->opcode == NVME_ADMIN_GET_LOG_PAGE) {
    // ioctl asked about smart attributes
    if (admin_cmd->cdw10 == NVME_SMART_INTEL_CDW10) {
      // set intel specific attributes
      struct nvme_additional_smart_log *intel_smart_log =
          (struct nvme_additional_smart_log *)addr;
      intel_smart_log->program_fail_cnt.norm = 100;
      intel_smart_log->program_fail_cnt.raw[0] = 3;
      intel_smart_log->erase_fail_cnt.raw[0] = 7;
      intel_smart_log->nand_bytes_written.raw[0] = 1;
      intel_smart_log->host_bytes_written.raw[0] = 2;
      intel_smart_log->timed_workload_timer.raw[0] = 10;
      return 0;
    } else if (admin_cmd->cdw10 ==
               NVME_SMART_CDW10(sizeof(union nvme_smart_log))) {
      // set generic smart attributes
      union nvme_smart_log *smart_log = (union nvme_smart_log *)addr;
      smart_log->data.critical_warning = 0x04; /* reliability degraded */
      /* 300 K, little endian */
      smart_log->data.temperature[0] = 300 & 0xff;
      smart_log->data.temperature[1] = 300 >> 8;
      smart_log->data.temp_sensor[0] = htole16(310);
      smart_log->data.percent_used = 30;
      smart_log->data.data_units_read[0] = 2;
      smart_log->data.data_units_written[1] = 1; /* 256 */
      smart_log->data.power_on_hours[0] = 5;
      smart_log->data.media_errors[0] = 1;
      return 0;
    }
  }
  return -1; // functionality not mocked
};

int open(const char *__path, int __oflag, ...) {
  if (__path == CORRECT_DEV_PATH) {
    return 0;
  }
  return -1;
}

/* find_metric returns the metric in fam with the label "lname" set to
 * "lvalue", or NULL. If lname is NULL, the first metric is returned. */
static metric_t *find_metric(metric_family_t *fam, char const *lname,
                             char const *lvalue) {
  for (size_t i = 0; i < fam->metric.num; i++) {
    metric_t *m = fam->metric.ptr + i;
    if (lname == NULL) {
      return m;
    }
    char const *v = metric_label_get(m, lname);
    if (v != NULL && strcmp(v, lvalue) == 0) {
      return m;
    }
  }
  return NULL;
}

static void reset_fams(metric_family_t *fams) {
  for (size_t i = 0; i < FAM_MAX; i++) {
    metric_family_metric_reset(&fams[i]);
  }
}

DEF_TEST(le_to_counter) {
  struct {
    uint8_t data[16];
    size_t sz;
    counter_t want;
  } cases[] = {
      {.data = {0}, .sz = 16, .want = 0},
      {.data = {0x01, 0x02}, .sz = 16, .want = 0x0201},
      /* 48 bit value, as used by the Intel additional SMART log */
      {.data = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06},
       .sz = 6,
       .want = UINT64_C(0x060504030201)},
      /* bytes beyond sz are ignored */
      {.data = {0x01, 0, 0, 0, 0, 0, 0xff}, .sz = 6, .want = 1},
      /* largest value that fits into a counter_t */
      {.data = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff},
       .sz = 16,
       .want = UINT64_MAX},
      /* bit 64 set: saturates */
      {.data = {[8] = 0x01}, .sz = 16, .want = UINT64_MAX},
      /* most significant byte set: saturates */
      {.data = {0x01, [15] = 0x80}, .sz = 16, .want = UINT64_MAX},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    EXPECT_EQ_UINT64(cases[i].want, le_to_counter(cases[i].data, cases[i].sz));
  }

  /* saturating_mul is used to convert NVMe data units to bytes. */
  EXPECT_EQ_UINT64(1024000, saturating_mul(2, NVME_DATA_UNIT_BYTES));
  EXPECT_EQ_UINT64(UINT64_MAX,
                   saturating_mul(UINT64_MAX, NVME_DATA_UNIT_BYTES));
  EXPECT_EQ_UINT64(0, saturating_mul(UINT64_MAX, 0));

  return 0;
}

DEF_TEST(disk_labels) {
  smart_disk_t disk = {0};
  use_serial = false;
  CHECK_ZERO(smart_disk_init(&disk, "nvme0n1", "S123", "Model", NULL));
  EXPECT_EQ_STR("nvme0n1", metric_label_get(&disk.m_disk, "hw.id"));
  EXPECT_EQ_STR("nvme0n1", metric_label_get(&disk.m_disk, "hw.name"));
  EXPECT_EQ_STR("S123", metric_label_get(&disk.m_disk, "hw.serial_number"));
  EXPECT_EQ_STR("Model", metric_label_get(&disk.m_disk, "hw.model"));
  OK(metric_label_get(&disk.m_disk, "hw.vendor") == NULL);
  OK(metric_label_get(&disk.m_disk, "hw.type") == NULL);
  EXPECT_EQ_STR("S123", metric_label_get(&disk.m_hw, "hw.serial_number"));
  EXPECT_EQ_STR("physical_disk", metric_label_get(&disk.m_hw, "hw.type"));
  smart_disk_reset(&disk);

  /* With UseSerial, the serial number is used as ID. */
  use_serial = true;
  CHECK_ZERO(smart_disk_init(&disk, "nvme0n1", "S123", NULL, NULL));
  EXPECT_EQ_STR("S123", metric_label_get(&disk.m_disk, "hw.id"));
  EXPECT_EQ_STR("nvme0n1", metric_label_get(&disk.m_disk, "hw.name"));
  EXPECT_EQ_STR("S123", metric_label_get(&disk.m_hw, "hw.id"));
  smart_disk_reset(&disk);

  /* Without serial number, UseSerial falls back to the kernel name. */
  CHECK_ZERO(smart_disk_init(&disk, "sda", NULL, NULL, NULL));
  EXPECT_EQ_STR("sda", metric_label_get(&disk.m_disk, "hw.id"));
  OK(metric_label_get(&disk.m_disk, "hw.serial_number") == NULL);
  smart_disk_reset(&disk);

  use_serial = false;
  return 0;
}

DEF_TEST(nvme_metrics) {
  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));

  smart_disk_t disk = {0};
  CHECK_ZERO(smart_disk_init(&disk, "nvme0n1", "S123", NULL, NULL));

  CHECK_ZERO(smart_read_nvme_disk(CORRECT_DEV_PATH, &disk, fams));

  metric_t *m =
      find_metric(&fams[FAM_TEMPERATURE], "hw.sensor_location", "composite");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_DOUBLE(300 - 273.15, m->value.gauge);
  EXPECT_EQ_STR("physical_disk", metric_label_get(m, "hw.type"));
  m = find_metric(&fams[FAM_TEMPERATURE], "hw.sensor_location", "1");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_DOUBLE(310 - 273.15, m->value.gauge);
  /* sensors reporting zero are not implemented and must be skipped */
  EXPECT_EQ_PTR(NULL,
                find_metric(&fams[FAM_TEMPERATURE], "hw.sensor_location", "2"));

  m = find_metric(&fams[FAM_NVME_CRITICAL_WARNING], "warning", "reliability");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_DOUBLE(1, m->value.gauge);
  m = find_metric(&fams[FAM_NVME_CRITICAL_WARNING], "warning", "spare");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_DOUBLE(0, m->value.gauge);

  m = find_metric(&fams[FAM_ENDURANCE_UTILIZATION], NULL, NULL);
  CHECK_NOT_NULL(m);
  EXPECT_EQ_DOUBLE(0.7, m->value.gauge);

  m = find_metric(&fams[FAM_IO], "disk.io.direction", "read");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_UINT64(2 * 512000, m->value.counter);
  m = find_metric(&fams[FAM_IO], "disk.io.direction", "write");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_UINT64(256 * 512000, m->value.counter);

  m = find_metric(&fams[FAM_POWER_ON_TIME], NULL, NULL);
  CHECK_NOT_NULL(m);
  EXPECT_EQ_DOUBLE(5 * 3600, m->value.counter_fp);

  m = find_metric(&fams[FAM_ERRORS], "error.type", "media");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_UINT64(1, m->value.counter);
  EXPECT_EQ_STR("nvme0n1", metric_label_get(m, "hw.id"));
  EXPECT_EQ_STR("S123", metric_label_get(m, "hw.serial_number"));

  reset_fams(fams);

  CHECK_ZERO(smart_read_nvme_intel_disk(CORRECT_DEV_PATH, &disk, fams));

  m = find_metric(&fams[FAM_ERRORS], "error.type", "program_fail");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_UINT64(3, m->value.counter);
  m = find_metric(&fams[FAM_ERRORS], "error.type", "erase_fail");
  CHECK_NOT_NULL(m);
  EXPECT_EQ_UINT64(7, m->value.counter);

  m = find_metric(&fams[FAM_NVME_NAND_WRITTEN], NULL, NULL);
  CHECK_NOT_NULL(m);
  EXPECT_EQ_UINT64(32 << 20, m->value.counter);
  m = find_metric(&fams[FAM_NVME_HOST_WRITTEN], NULL, NULL);
  CHECK_NOT_NULL(m);
  EXPECT_EQ_UINT64(64 << 20, m->value.counter);

  m = find_metric(&fams[FAM_NVME_TIMED_WORKLOAD_TIME], NULL, NULL);
  CHECK_NOT_NULL(m);
  EXPECT_EQ_UINT64(600, m->value.counter);

  reset_fams(fams);
  smart_disk_reset(&disk);
  return 0;
}

DEF_TEST(x) {
  int ret;

  metric_family_t fams[FAM_MAX];
  memcpy(fams, fams_template, sizeof(fams));
  smart_disk_t disk = {0};
  CHECK_ZERO(smart_disk_init(&disk, "stub", NULL, NULL, NULL));

  ret = get_vendor_id(CORRECT_DEV_PATH);
  EXPECT_EQ_INT(VENDOR_ID, ret);

  VENDOR_ID = 0x0;
  ret = get_vendor_id(CORRECT_DEV_PATH);
  EXPECT_EQ_INT(VENDOR_ID, ret);
  VENDOR_ID = INTEL_VID;

  ret = get_vendor_id(INCORRECT_DEV_PATH);
  EXPECT_EQ_INT(-1, ret);

  ret = smart_read_nvme_intel_disk(CORRECT_DEV_PATH, &disk, fams);
  EXPECT_EQ_INT(0, ret);

  ret = smart_read_nvme_intel_disk(INCORRECT_DEV_PATH, &disk, fams);
  EXPECT_EQ_INT(-1, ret);

  ret = smart_read_nvme_disk(CORRECT_DEV_PATH, &disk, fams);
  EXPECT_EQ_INT(0, ret);

  ret = smart_read_nvme_disk(INCORRECT_DEV_PATH, &disk, fams);
  EXPECT_EQ_INT(-1, ret);

  reset_fams(fams);
  smart_disk_reset(&disk);
  return 0;
}

int main(void) {
  RUN_TEST(x);
  RUN_TEST(le_to_counter);
  RUN_TEST(disk_labels);
  RUN_TEST(nvme_metrics);
  END_TEST;
}
